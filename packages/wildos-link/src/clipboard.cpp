#include "clipboard.h"

#include "packet.h"
#include "service.h"

#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace
{
const QString Panel = QStringLiteral("org.wildos.clipboard");
const QString PanelPath = QStringLiteral("/org/wildos/clipboard/Linked");
const QString PanelInterface = QStringLiteral("org.wildos.LinkedClipboard");
const QString Server = QStringLiteral("org.freedesktop.Notifications");
const QString ServerPath = QStringLiteral("/org/freedesktop/Notifications");
const QString Feature = QStringLiteral("clipboard");
const QString Copied = QStringLiteral("kdeconnect.clipboard");
const QString OnConnect = QStringLiteral("kdeconnect.clipboard.connect");
// Long enough for any sensible copy; a bigger one is a file, which goes
// through Files instead. The panel has the same limit.
constexpr int MaxBytes = 512 * 1024;
// Some programs set the clipboard several times for one copy.
constexpr int SettleMs = 150;
// The panel may have to wait for the program that owns the clipboard.
constexpr int PanelTimeoutMs = 5000;

QDBusPendingCall askPanel(const QString &method, const QVariantList &arguments = {})
{
    QDBusMessage call = QDBusMessage::createMethodCall(Panel, PanelPath, PanelInterface, method);
    call.setArguments(arguments);
    return QDBusConnection::sessionBus().asyncCall(call, PanelTimeoutMs);
}

qint64 now()
{
    return QDateTime::currentMSecsSinceEpoch();
}
}

Clipboard::Clipboard(Service *service)
    : QObject(service)
    , m_service(service)
    , m_settle(new QTimer(this))
{
    m_settle->setSingleShot(true);
    m_settle->setInterval(SettleMs);
    connect(m_settle, &QTimer::timeout, this, &Clipboard::share);
    connect(service, &Service::PacketReceived, this, [this](const QString &type, const QString &id, const QString &body) {
        onPacket(type, id, body);
    });
    connect(service, &Service::PresenceChanged, this, [this](const QString &id, const QString &presence) {
        if (presence == QLatin1String("near")) {
            offer(id);
        }
    });
    QDBusConnection::sessionBus().connect(Panel, PanelPath, PanelInterface, QStringLiteral("Changed"), this, SLOT(onChanged()));
}

void Clipboard::copyHere(const QString &text, bool secret)
{
    put(text, secret, now(), QString());
}

void Clipboard::onChanged()
{
    ++m_turn;
    m_settle->start();
}

// Asks the panel for the text on the clipboard: one an app here copied, or
// empty when there is nothing to share.
void Clipboard::read(const std::function<void(const QByteArray &)> &then)
{
    const quint64 turn = m_turn;
    auto *watcher = new QDBusPendingCallWatcher(askPanel(QStringLiteral("Current")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, turn, then](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QByteArray, QString> reply = *w;
        if (reply.isError()) {
            qInfo("wildos-link: clipboard not shared, the clipboard panel did not answer: %s", qPrintable(reply.error().message()));
            return;
        }
        // Changed since: the next reading is about the new one.
        if (turn != m_turn) {
            return;
        }
        // Not a new copy, and its time is known already.
        if (reply.argumentAt<1>() == QLatin1String("device")) {
            return;
        }
        then(reply.argumentAt<1>() == QLatin1String("app") ? reply.argumentAt<0>() : QByteArray());
    });
}

void Clipboard::share()
{
    QStringList takers;
    for (const DeviceRecord &device : m_service->store()->devices()) {
        if (m_service->usable(device.id, Feature)) {
            takers.append(device.id);
        }
    }
    const qint64 when = now();
    if (takers.isEmpty()) {
        m_changed = when;
        return;
    }
    read([this, takers, when](const QByteArray &text) {
        const QByteArray hash = text.isEmpty() ? QByteArray() : QCryptographicHash::hash(text, QCryptographicHash::Sha256);
        if (hash != m_sent || m_sent.isEmpty()) {
            m_sent = hash;
            m_sentTo.clear();
            m_changed = when;
        }
        if (text.isEmpty()) {
            return;
        }
        for (const QString &id : takers) {
            if (!m_sentTo.contains(id) && send(id, text, 0)) {
                m_sentTo.insert(id);
            }
        }
    });
}

// On connecting, each side offers what was copied on it with when that was,
// and the newer one wins.
void Clipboard::offer(const QString &deviceId)
{
    if (m_changed == 0 || !m_service->usable(deviceId, Feature)) {
        return;
    }
    read([this, deviceId](const QByteArray &text) {
        if (!text.isEmpty()) {
            send(deviceId, text, m_changed);
        }
    });
}

bool Clipboard::send(const QString &deviceId, const QByteArray &text, qint64 timestamp)
{
    QJsonObject body{{QStringLiteral("content"), QString::fromUtf8(text)}};
    if (timestamp != 0) {
        body.insert(QStringLiteral("timestamp"), timestamp);
    }
    const Packet packet = Packet::make(timestamp != 0 ? OnConnect : Copied, body);
    // Control characters grow in JSON, and the other end hangs up on a line
    // that is too long.
    if (packet.serialise().size() > MaxPacketLine) {
        return false;
    }
    return m_service->sendPacket(deviceId, packet);
}

void Clipboard::put(const QString &text, bool secret, qint64 when, const QString &copiedOn)
{
    ++m_turn;
    m_sent.clear();
    m_sentTo.clear();
    m_changed = when;
    auto *watcher = new QDBusPendingCallWatcher(askPanel(QStringLiteral("Set"), {text.toUtf8(), secret}), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, copiedOn](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<bool> reply = *w;
        if (reply.isError()) {
            qWarning("wildos-link: could not reach the clipboard: %s", qPrintable(reply.error().message()));
        } else if (reply.value() && !copiedOn.isEmpty()) {
            showCopiedOn(copiedOn);
        }
    });
}

void Clipboard::showCopiedOn(const QString &deviceId)
{
    const DeviceRecord *device = m_service->store()->device(deviceId);
    if (!device) {
        return;
    }
    QDBusInterface server(Server, ServerPath, Server);
    const QDBusReply<uint> reply = server.call(
        QStringLiteral("Notify"), tr("Linked devices"), m_toast, QStringLiteral("edit-paste"), tr("Copied on %1").arg(device->name), QString(),
        QStringList(),
        QVariantMap{{QStringLiteral("urgency"), QVariant::fromValue(uchar(0))},
                    {QStringLiteral("transient"), true},
                    {QStringLiteral("suppress-sound"), true},
                    {QStringLiteral("x-wildos-link"), true},
                    {QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.Settings")}},
        3000);
    m_toast = reply.isValid() ? reply.value() : 0;
}

void Clipboard::onPacket(const QString &type, const QString &deviceId, const QString &body)
{
    if (type != Copied && type != OnConnect) {
        return;
    }
    const QJsonObject object = QJsonDocument::fromJson(body.toUtf8()).object();
    const QString text = object.value(QStringLiteral("content")).toString();
    if (text.isEmpty() || text.toUtf8().size() > MaxBytes) {
        return;
    }
    const bool secret = object.value(QStringLiteral("sensitive")).toBool();
    if (type == Copied) {
        put(text, secret, now(), deviceId);
        return;
    }
    // A clock that runs ahead must not win for ever.
    const qint64 when = qMin(object.value(QStringLiteral("timestamp")).toInteger(), now());
    if (when > m_changed) {
        put(text, secret, when, QString());
    }
}
