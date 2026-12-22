#include "phonelink.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QFile>
#include <QProcess>

#include <unistd.h>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace
{
const QString Service = QStringLiteral("org.wildos.Link");
const QString Path = QStringLiteral("/org/wildos/Link");
const QString Interface = QStringLiteral("org.wildos.Link");

QVariantMap unwrap(const QVariant &value)
{
    if (value.canConvert<QDBusArgument>()) {
        QVariantMap map;
        value.value<QDBusArgument>() >> map;
        return map;
    }
    return value.toMap();
}

// a{sv} values that are themselves maps (enabled) come back as
// QDBusArgument; QML needs plain maps.
QVariantMap tidy(const QVariantMap &device)
{
    QVariantMap out = device;
    out.insert(QStringLiteral("enabled"), unwrap(device.value(QStringLiteral("enabled"))));
    return out;
}

QString reasonText(const QString &reason)
{
    if (reason == QLatin1String("refused")) {
        return QCoreApplication::translate("PhoneLink", "Pairing was turned down on one of the screens.");
    }
    if (reason == QLatin1String("mismatch")) {
        return QCoreApplication::translate("PhoneLink", "The other device could not prove who it is, so it was not linked. Try again.");
    }
    if (reason == QLatin1String("timeout")) {
        return QCoreApplication::translate("PhoneLink", "Nothing answered in two minutes. Try again when the other device is ready.");
    }
    if (reason == QLatin1String("unreachable")) {
        return QCoreApplication::translate("PhoneLink", "That PC could not be reached. Check Link a device is still open on it.");
    }
    if (reason == QLatin1String("cancelled")) {
        return {};
    }
    return QCoreApplication::translate("PhoneLink", "The connection dropped before pairing finished. Try again.");
}

QVariantList readList(const QDBusArgument &arg)
{
    QVariantList list;
    arg.beginArray();
    while (!arg.atEnd()) {
        QVariantMap device;
        arg >> device;
        list.append(tidy(device));
    }
    arg.endArray();
    return list;
}
}

PhoneLink::PhoneLink(QObject *parent)
    : QObject(parent)
    , m_installed(QFile::exists(QStringLiteral("/usr/libexec/wildos/wildos-link")))
{
}

QDBusInterface *PhoneLink::link()
{
    if (!m_installed) {
        return nullptr;
    }
    if (!m_link) {
        m_link = new QDBusInterface(Service, Path, Interface, QDBusConnection::sessionBus(), this);
        m_link->setTimeout(10000);
    }
    connectSignals();
    return m_link;
}

void PhoneLink::connectSignals()
{
    if (m_signalsConnected) {
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(Service, Path, Interface, QStringLiteral("DeviceChanged"), this, SLOT(onDeviceChanged(QString, QVariantMap)));
    bus.connect(Service, Path, Interface, QStringLiteral("DeviceRemoved"), this, SLOT(onDeviceRemoved(QString)));
    bus.connect(Service, Path, Interface, QStringLiteral("PairingCode"), this, SLOT(onPairingCode(QString, QString, QString, QString)));
    bus.connect(Service, Path, Interface, QStringLiteral("PairingFinished"), this, SLOT(onPairingFinished(QString, QString, QString)));
    bus.connect(Service, Path, Interface, QStringLiteral("PairingChanged"), this, SLOT(onPairingChanged(bool)));
    bus.connect(Service, Path, Interface, QStringLiteral("NearbyChanged"), this, SLOT(onNearbyChanged(QDBusMessage)));
    m_signalsConnected = true;
}

void PhoneLink::refresh()
{
    QDBusInterface *iface = link();
    if (!iface) {
        return;
    }
    auto *watcher = new QDBusPendingCallWatcher(iface->asyncCall(QStringLiteral("Devices")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        QVariantList devices;
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            devices = readList(reply.arguments().first().value<QDBusArgument>());
        }
        // Newest link first, as the page lists them.
        std::stable_sort(devices.begin(), devices.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("lastSeen")).toLongLong() > b.toMap().value(QStringLiteral("lastSeen")).toLongLong();
        });
        m_devices = devices;
        m_loaded = true;
        Q_EMIT changed();
    });
}

QVariantList PhoneLink::phones() const
{
    QVariantList list;
    for (const QVariant &value : m_devices) {
        if (value.toMap().value(QStringLiteral("type")).toString() == QLatin1String("phone")) {
            list.append(value);
        }
    }
    return list;
}

QVariantMap PhoneLink::phone() const
{
    const QVariantList list = phones();
    return list.isEmpty() ? QVariantMap() : list.first().toMap();
}

QVariantMap PhoneLink::device(const QString &id) const
{
    for (const QVariant &value : m_devices) {
        if (value.toMap().value(QStringLiteral("id")).toString() == id) {
            return value.toMap();
        }
    }
    return {};
}

void PhoneLink::onDeviceChanged(const QString &id, const QVariantMap &device)
{
    const QVariantMap clean = tidy(device);
    for (int i = 0; i < m_devices.size(); ++i) {
        if (m_devices.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
            m_devices[i] = clean;
            Q_EMIT changed();
            return;
        }
    }
    m_devices.prepend(clean);
    Q_EMIT changed();
}

void PhoneLink::onDeviceRemoved(const QString &id)
{
    for (int i = 0; i < m_devices.size(); ++i) {
        if (m_devices.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
            m_devices.removeAt(i);
            Q_EMIT changed();
            return;
        }
    }
}

void PhoneLink::onNearbyChanged(const QDBusMessage &message)
{
    if (message.arguments().isEmpty()) {
        return;
    }
    QVariantList list;
    // Only the ones that can be paired with, and not already linked. One
    // that is linked but not connected may have forgotten this PC, and
    // linking the two again is what puts that right.
    for (const QVariant &value : readList(message.arguments().first().value<QDBusArgument>())) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("pairing")).toBool() && !(entry.value(QStringLiteral("linked")).toBool() && device(entry.value(QStringLiteral("id")).toString()).value(QStringLiteral("reachable")).toBool())) {
            list.append(entry);
        }
    }
    m_nearby = list;
    Q_EMIT nearbyChanged();
}

void PhoneLink::pairWith(const QString &id)
{
    if (m_pairingState != QLatin1String("waiting")) {
        return;
    }
    QDBusInterface *iface = link();
    if (!iface) {
        return;
    }
    auto *watcher = new QDBusPendingCallWatcher(iface->asyncCall(QStringLiteral("PairWith"), id), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        // Busy: the other person was a moment quicker, and the code is on
        // its way.
        if (w->isError() && !w->error().name().endsWith(QLatin1String(".Busy")) && m_pairingState == QLatin1String("waiting")) {
            m_pairingError = reasonText(QStringLiteral("unreachable"));
            setPairing(QStringLiteral("failed"));
        }
    });
}

void PhoneLink::setPairing(const QString &state)
{
    m_pairingState = state;
    Q_EMIT pairingChanged();
}

void PhoneLink::startPairing()
{
    QDBusInterface *iface = link();
    if (!iface) {
        return;
    }
    m_pairingCode.clear();
    m_pairingPeer.clear();
    m_pairingPeerType.clear();
    m_pairingError.clear();
    m_nearby.clear();
    Q_EMIT nearbyChanged();
    setPairing(QStringLiteral("waiting"));
    auto *watcher = new QDBusPendingCallWatcher(iface->asyncCall(QStringLiteral("Pair"), QStringLiteral("network")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            m_pairingError = tr("Pairing could not start: %1").arg(reply.error().message());
            setPairing(QStringLiteral("failed"));
            return;
        }
        m_pairingId = reply.value();
    });
}

void PhoneLink::confirmPairing(bool accept)
{
    if (m_pairingId.isEmpty() || m_pairingState != QLatin1String("code")) {
        return;
    }
    call(QStringLiteral("ConfirmPairing"), {m_pairingId, accept}, tr("The answer did not reach the phone link."));
    if (accept) {
        setPairing(QStringLiteral("confirming"));
    }
}

void PhoneLink::cancelPairing()
{
    if (m_pairingState.isEmpty()) {
        return;
    }
    if (m_pairingState == QLatin1String("code")) {
        call(QStringLiteral("ConfirmPairing"), {m_pairingId, false}, QString());
    }
    call(QStringLiteral("CancelPairing"), {}, QString());
    m_pairingId.clear();
    m_nearby.clear();
    Q_EMIT nearbyChanged();
    setPairing(QString());
}

void PhoneLink::onPairingCode(const QString &pairingId, const QString &code, const QString &peerName, const QString &peerType)
{
    if ((peerType != QLatin1String("phone") && peerType != QLatin1String("desktop")) || (!m_pairingId.isEmpty() && pairingId != m_pairingId)) {
        return;
    }
    m_pairingId = pairingId;
    m_pairingCode = code;
    m_pairingPeer = peerName;
    m_pairingPeerType = peerType;
    setPairing(QStringLiteral("code"));
}

void PhoneLink::onPairingFinished(const QString &pairingId, const QString &id, const QString &reason)
{
    if (pairingId != m_pairingId || m_pairingState.isEmpty()) {
        return;
    }
    if (!id.isEmpty()) {
        setPairing(QStringLiteral("done"));
        refresh();
        return;
    }
    m_pairingError = reasonText(reason);
    setPairing(m_pairingError.isEmpty() ? QString() : QStringLiteral("failed"));
}

void PhoneLink::onPairingChanged(bool open)
{
    // Closed without a result, for instance on the two-minute limit, which
    // reports itself through PairingFinished only once a phone had connected.
    if (!open && (m_pairingState == QLatin1String("waiting"))) {
        m_pairingError = reasonText(QStringLiteral("timeout"));
        setPairing(QStringLiteral("failed"));
    }
}

void PhoneLink::unpair(const QString &id)
{
    call(QStringLiteral("Unpair"), {id}, tr("The device could not be unlinked. Try again."));
}

void PhoneLink::setFeature(const QString &id, const QString &feature, bool on)
{
    call(QStringLiteral("SetFeature"), {id, feature, on}, tr("That setting could not be changed. Try again."));
}

void PhoneLink::ring(const QString &id)
{
    call(QStringLiteral("Send"), {id, QStringLiteral("kdeconnect.findmyphone.request"), QStringLiteral("{}")},
         tr("Your phone is not connected, so it could not ring."));
}

void PhoneLink::sendFiles(const QString &id, const QList<QUrl> &urls)
{
    QDBusInterface *iface = link();
    if (!iface) {
        return;
    }
    int failures = 0;
    for (const QUrl &url : urls) {
        QFile file(url.toLocalFile());
        if (!url.isLocalFile() || !QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)) {
            ++failures;
            continue;
        }
        const QString body = QString::fromUtf8(
            QJsonDocument(QJsonObject{{QStringLiteral("filename"), QFileInfo(file).fileName()}}).toJson(QJsonDocument::Compact));
        // The service takes its own copy of the descriptor before the
        // call returns, so the file can close here.
        const QDBusMessage reply = iface->call(QStringLiteral("SendPayload"), id, QStringLiteral("kdeconnect.share.request"), body,
                                               QVariant::fromValue(QDBusUnixFileDescriptor(file.handle())), qint64(file.size()));
        if (reply.type() != QDBusMessage::ReplyMessage) {
            ++failures;
        }
    }
    if (failures > 0) {
        const bool phone = device(id).value(QStringLiteral("type")).toString() == QLatin1String("phone");
        if (phone) {
            Q_EMIT failed(failures == urls.size() ? tr("The files did not go. Check your phone is in reach with Files and photos on.")
                                                  : tr("Some files did not go. Check your phone is in reach and send those again."));
        } else {
            Q_EMIT failed(failures == urls.size() ? tr("The files did not go. Check the PC is connected with Send files on.")
                                                  : tr("Some files did not go. Check the PC is connected and send those again."));
        }
    }
}

bool PhoneLink::approver(const QString &id) const
{
    return QFile::exists(QStringLiteral("/etc/wildos/link-approvers/%1/%2.pub").arg(::getuid()).arg(id));
}

void PhoneLink::setApprover(const QString &id, bool on)
{
    QString key;
    for (const QVariant &value : std::as_const(m_devices)) {
        const QVariantMap phone = value.toMap();
        if (phone.value(QStringLiteral("id")).toString() == id) {
            key = phone.value(QStringLiteral("identityKey")).toString();
        }
    }
    if (on && key.isEmpty()) {
        Q_EMIT approverChanged();
        return;
    }
    auto *process = new QProcess(this);
    const QStringList args = on ? QStringList{QStringLiteral("/usr/libexec/wildos/wildos-link-approvers-add"), id, key}
                                : QStringList{QStringLiteral("/usr/libexec/wildos/wildos-link-approvers-remove"), id};
    connect(process, &QProcess::finished, this, [this, process, id, on] {
        process->deleteLater();
        // The phone answers approval requests only with approve switched on
        // there too.
        if (approver(id) == on) {
            setFeature(id, QStringLiteral("approve"), on);
        }
        Q_EMIT approverChanged();
    });
    process->start(QStringLiteral("pkexec"), args);
}

bool PhoneLink::enabled(const QString &id, const QString &feature) const
{
    for (const QVariant &value : m_devices) {
        const QVariantMap phone = value.toMap();
        if (phone.value(QStringLiteral("id")).toString() == id) {
            return phone.value(QStringLiteral("enabled")).toMap().value(feature).toBool();
        }
    }
    return false;
}

void PhoneLink::call(const QString &method, const QVariantList &args, const QString &failure)
{
    QDBusInterface *iface = link();
    if (!iface) {
        return;
    }
    auto *watcher = new QDBusPendingCallWatcher(iface->asyncCallWithArgumentList(method, args), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, failure](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<> reply = *w;
        if (reply.isError() && !failure.isEmpty()) {
            Q_EMIT failed(failure);
        }
    });
}
