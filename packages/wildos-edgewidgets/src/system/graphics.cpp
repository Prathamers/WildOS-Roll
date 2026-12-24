#include "graphics.h"
#include "nvidia.h"
#include "sysfiles.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QThread>

#include <unistd.h>
#include <algorithm>

namespace
{
// A sleeping card is checked on less often: each check through NVML wakes
// the driver, if not the card.
constexpr int sleepingCardEverySeconds = 5;

bool isDisplay(const QString &device)
{
    return SysFiles::firstLine(device + QStringLiteral("/class")).startsWith("0x03");
}
}

Graphics *Graphics::instance()
{
    static Graphics *self = new Graphics;
    return self;
}

Graphics *Graphics::create(QQmlEngine *, QJSEngine *engine)
{
    Graphics *self = instance();
    engine->setObjectOwnership(self, QJSEngine::CppOwnership);
    return self;
}

Graphics::Graphics(QObject *parent)
    : SystemReading(parent)
{
    find();
}

void Graphics::find()
{
    if (QFileInfo::exists(QStringLiteral("/proc/driver/nvidia/version"))) {
        const QDir pci(QStringLiteral("/sys/bus/pci/devices"));
        const QStringList devices = pci.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        int displays = 0;
        for (const QString &entry : devices) {
            const QString device = pci.filePath(entry);
            if (!isDisplay(device)) {
                continue;
            }
            ++displays;
            if (m_nvidiaDevice.isEmpty() && SysFiles::firstLine(device + QStringLiteral("/vendor")) == "0x10de"
                && QFileInfo(device + QStringLiteral("/driver")).symLinkTarget().endsWith(QLatin1String("/nvidia"))) {
                m_nvidiaDevice = device;
            }
        }
        if (!m_nvidiaDevice.isEmpty()) {
            m_nvidia = true;
            // Runtime power management on, beside another card that drives
            // the screen: a laptop whose NVIDIA card sleeps when idle.
            m_nvidiaSleeps = displays > 1 && SysFiles::firstLine(m_nvidiaDevice + QStringLiteral("/power/control")) == "auto";
            return;
        }
    }

    const QDir drm(QStringLiteral("/sys/class/drm"));
    static const QRegularExpression cardName(QStringLiteral("^card\\d+$"));
    qint64 bestMemory = -1;
    bool bestBusy = false;
    const QStringList cards = drm.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &card : cards) {
        if (!cardName.match(card).hasMatch()) {
            continue;
        }
        const QString device = drm.filePath(card) + QStringLiteral("/device");
        const QString busy = device + QStringLiteral("/gpu_busy_percent");
        const bool hasBusy = QFileInfo::exists(busy);
        QString temperature;
        const QDir hwmon(device + QStringLiteral("/hwmon"));
        const QStringList sensors = hwmon.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &sensor : sensors) {
            if (QFileInfo::exists(hwmon.filePath(sensor) + QStringLiteral("/temp1_input"))) {
                temperature = hwmon.filePath(sensor) + QStringLiteral("/temp1_input");
                break;
            }
        }
        if (!hasBusy && temperature.isEmpty()) {
            continue;
        }
        const qint64 memory = SysFiles::number(device + QStringLiteral("/mem_info_vram_total"), 0);
        // A card that reports its load beats one that does not; then the
        // one with more of its own memory, the add-in card beside a
        // processor's built-in graphics.
        if ((hasBusy && !bestBusy) || (hasBusy == bestBusy && memory > bestMemory)) {
            bestBusy = hasBusy;
            bestMemory = memory;
            m_busyFile = hasBusy ? busy : QString();
            m_temperatureFile = temperature;
            m_usedFile = memory > 0 ? device + QStringLiteral("/mem_info_vram_used") : QString();
            m_totalFile = memory > 0 ? device + QStringLiteral("/mem_info_vram_total") : QString();
        }
    }
    if (!m_busyFile.isEmpty()) {
        return;
    }

    // Intel's graphics, built in or not, report their load only through
    // performance counters closed to users here, and the built-in ones have
    // no sensor of their own. Each app's fdinfo still says how long it kept
    // each engine busy and how much memory it holds there.
    for (const QString &card : cards) {
        if (!cardName.match(card).hasMatch()) {
            continue;
        }
        const QString device = drm.filePath(card) + QStringLiteral("/device");
        const QString driver = QFileInfo(QFileInfo(device + QStringLiteral("/driver")).symLinkTarget()).fileName();
        if (driver != QLatin1String("i915") && driver != QLatin1String("xe")) {
            continue;
        }
        m_fdinfo = true;
        m_pciSlot = QFileInfo(QFileInfo(device).canonicalFilePath()).fileName();
        m_busyFile.clear();
        m_usedFile.clear();
        m_totalFile.clear();
        if (m_temperatureFile.isEmpty()) {
            m_temperatureFile = SysFiles::processorTemperatureFile();
        }
        return;
    }
}

namespace
{
// fdinfo gives sizes as a number of bytes, KiB or MiB.
qint64 bytes(const QByteArray &value)
{
    const QList<QByteArray> parts = value.simplified().split(' ');
    qint64 n = parts.value(0).toLongLong();
    const QByteArray unit = parts.value(1);
    if (unit == "KiB") {
        n *= 1024;
    } else if (unit == "MiB") {
        n *= 1024 * 1024;
    } else if (unit == "GiB") {
        n *= qint64(1024) * 1024 * 1024;
    }
    return n;
}
}

void Graphics::readFdinfo()
{
    // Which of this user's open files are the graphics card, looked for
    // afresh every ten seconds: going through every open file of every app
    // each second would cost more than the reading is worth.
    if (m_rescan-- <= 0 || m_drmFiles.isEmpty()) {
        m_rescan = 9;
        m_drmFiles.clear();
        const uint me = geteuid();
        const QDir proc(QStringLiteral("/proc"));
        const QStringList pids = proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &pid : pids) {
            if (!pid.at(0).isDigit() || QFileInfo(proc.filePath(pid)).ownerId() != me) {
                continue;
            }
            const QDir fds(proc.filePath(pid) + QStringLiteral("/fd"));
            const QFileInfoList links = fds.entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
            for (const QFileInfo &link : links) {
                if (link.symLinkTarget().startsWith(QLatin1String("/dev/dri/"))) {
                    m_drmFiles << proc.filePath(pid) + QStringLiteral("/fdinfo/") + link.fileName();
                }
            }
        }
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QHash<QString, Client> clients;
    qint64 memory = 0;
    for (const QString &path : std::as_const(m_drmFiles)) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        QString id;
        bool ours = false;
        Client client;
        qint64 total = 0;
        qint64 shared = 0;
        for (const QByteArray &line : file.readAll().split('\n')) {
            const int colon = line.indexOf(':');
            if (colon < 0) {
                continue;
            }
            const QByteArray key = line.left(colon);
            const QByteArray value = line.mid(colon + 1).trimmed();
            if (key == "drm-pdev") {
                ours = QString::fromLatin1(value) == m_pciSlot;
            } else if (key == "drm-client-id") {
                id = QString::fromLatin1(value);
            } else if (key.startsWith("drm-engine-") && !key.startsWith("drm-engine-capacity-") && value.endsWith(" ns")) {
                client.busy.insert(QString::fromLatin1(key.mid(11)), value.left(value.size() - 3).toLongLong());
            } else if (key.startsWith("drm-cycles-")) {
                client.cycles.insert(QString::fromLatin1(key.mid(11)), value.toLongLong());
            } else if (key.startsWith("drm-total-cycles-")) {
                client.totalCycles = std::max(client.totalCycles, value.toLongLong());
            } else if (key == "drm-total-system0" || key == "drm-total-gtt" || key == "drm-total-vram0") {
                total += bytes(value);
            } else if (key == "drm-shared-system0" || key == "drm-shared-gtt" || key == "drm-shared-vram0") {
                shared += bytes(value);
            }
        }
        // The same app can hold one client through several files.
        if (!ours || id.isEmpty() || clients.contains(id)) {
            continue;
        }
        clients.insert(id, client);
        // A buffer two apps share (each window and the compositor showing
        // it) is in both their figures; count it once.
        memory += total - shared / 2;
    }

    // Busy time on each engine since the last read, over every app; the
    // load is the busiest engine's share of that time.
    double load = -1;
    if (m_clientsAt > 0 && now > m_clientsAt) {
        QHash<QString, double> engines;
        qint64 elapsedCycles = 0;
        for (auto it = clients.cbegin(); it != clients.cend(); ++it) {
            const auto before = m_clients.constFind(it.key());
            if (before == m_clients.cend()) {
                continue;
            }
            for (auto e = it->busy.cbegin(); e != it->busy.cend(); ++e) {
                engines[e.key()] += double(std::max<qint64>(0, e.value() - before->busy.value(e.key(), e.value()))) / 1e6;
            }
            for (auto e = it->cycles.cbegin(); e != it->cycles.cend(); ++e) {
                engines[QStringLiteral("cycles ") + e.key()] += double(std::max<qint64>(0, e.value() - before->cycles.value(e.key(), e.value())));
            }
            elapsedCycles = std::max(elapsedCycles, it->totalCycles - before->totalCycles);
        }
        load = 0;
        const double elapsed = double(now - m_clientsAt);
        for (auto e = engines.cbegin(); e != engines.cend(); ++e) {
            const bool cycles = e.key().startsWith(QLatin1String("cycles "));
            const double share = cycles ? (elapsedCycles > 0 ? e.value() / double(elapsedCycles) : 0) : e.value() / elapsed;
            load = std::max(load, std::min(100.0, share * 100));
        }
    }
    m_clients = clients;
    m_clientsAt = now;

    m_usage = load;
    m_memoryUsed = memory;
    // Built-in graphics have no memory of their own: they borrow from the
    // PC's, which is what they can grow into.
    if (m_memoryTotal <= 0) {
        QFile meminfo(QStringLiteral("/proc/meminfo"));
        if (meminfo.open(QIODevice::ReadOnly)) {
            const QList<QByteArray> fields = meminfo.readLine().simplified().split(' ');
            m_memoryTotal = fields.value(1).toLongLong() * 1024;
        }
    }
}

void Graphics::start()
{
    // A minute that ended before a pause is not the last minute.
    m_history.clear();
    m_started = false;
    if (!m_nvidia) {
        return;
    }
    m_thread = new QThread(this);
    m_card = new NvidiaCard(m_nvidiaSleeps);
    m_card->moveToThread(m_thread);
    connect(m_card, &NvidiaCard::reading, this, &Graphics::fromNvidia);
    m_thread->start();
    m_asking = false;
    m_wait = 0;
}

void Graphics::stop()
{
    if (!m_thread) {
        return;
    }
    m_thread->quit();
    m_thread->wait();
    delete m_card;
    m_card = nullptr;
    delete m_thread;
    m_thread = nullptr;
}

// The load as of the reading before this one, so that a card that answers
// later, or is asked less often, still gives the graph one value a second.
void Graphics::remember()
{
    if (!m_started) {
        m_started = true;
        return;
    }
    const double load = std::max(0.0, m_usage);
    if (m_history.isEmpty()) {
        m_history.fill(load, historyLength);
    } else {
        m_history.removeFirst();
        m_history << load;
    }
    Q_EMIT historyChanged();
}

void Graphics::read()
{
    remember();
    if (m_nvidia) {
        if (m_nvidiaSleeps && SysFiles::firstLine(m_nvidiaDevice + QStringLiteral("/power/runtime_status")) != "active") {
            m_wait = 0;
            if (!m_asleep || m_usage != 0) {
                m_asleep = true;
                m_usage = 0;
                m_temperature = -1;
                Q_EMIT changed();
            }
            return;
        }
        if (m_nvidiaSleeps && m_wait-- > 0) {
            return;
        }
        m_wait = m_nvidiaSleeps ? sleepingCardEverySeconds - 1 : 0;
        // A reply still on its way (the driver waking the card) is waited
        // for rather than queued behind.
        if (!m_asking && m_card) {
            m_asking = true;
            QMetaObject::invokeMethod(m_card, &NvidiaCard::read, Qt::QueuedConnection);
        }
        return;
    }

    if (m_fdinfo) {
        readFdinfo();
        m_temperature = m_temperatureFile.isEmpty() ? -1 : SysFiles::degrees(m_temperatureFile);
        Q_EMIT changed();
        return;
    }

    m_usage = m_busyFile.isEmpty() ? -1 : double(SysFiles::number(m_busyFile, -1));
    m_temperature = m_temperatureFile.isEmpty() ? -1 : SysFiles::degrees(m_temperatureFile);
    m_memoryUsed = m_usedFile.isEmpty() ? 0 : SysFiles::number(m_usedFile, 0);
    m_memoryTotal = m_totalFile.isEmpty() ? 0 : SysFiles::number(m_totalFile, 0);
    Q_EMIT changed();
}

void Graphics::fromNvidia(double usage, double temperature, qint64 used, qint64 total)
{
    m_asking = false;
    if (!active()) {
        return;
    }
    m_asleep = false;
    m_usage = usage;
    m_temperature = temperature;
    m_memoryUsed = used;
    m_memoryTotal = total;
    Q_EMIT changed();
}
