#include "share.h"

#include "clipboard.h"
#include "service.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

namespace
{
const QString Server = QStringLiteral("org.freedesktop.Notifications");
const QString ServerPath = QStringLiteral("/org/freedesktop/Notifications");
}

Share::Share(Service *service, Clipboard *clipboard)
    : QObject(service)
    , m_service(service)
    , m_clipboard(clipboard)
{
    connect(service, &Service::PacketReceived, this,
            [this](const QString &type, const QString &id, const QString &body, qint64 packetId, bool hasPayload) {
                onPacket(type, id, body, packetId, hasPayload);
            });
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(Server, ServerPath, Server, QStringLiteral("ActionInvoked"), this, SLOT(onActionInvoked(uint, QString)));
    bus.connect(Server, ServerPath, Server, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
}

QString Share::safeName(const QString &name, const QString &fallback)
{
    QString out = QFileInfo(name).fileName();
    out.replace(QLatin1Char('/'), QLatin1Char('_')).replace(QLatin1Char('\\'), QLatin1Char('_'));
    out.remove(QChar(0));
    while (out.startsWith(QLatin1Char('.'))) {
        out.remove(0, 1);
    }
    out = out.left(200).trimmed();
    return out.isEmpty() ? fallback : out;
}

QString Share::freePath(const QString &directory, const QString &name)
{
    const QFileInfo info(name);
    const QString base = info.completeBaseName().isEmpty() ? name : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
    QString path = directory + QLatin1Char('/') + name;
    for (int n = 2; QFile::exists(path) || QFile::exists(path + QStringLiteral(".part")); ++n) {
        path = directory + QLatin1Char('/') + base + QStringLiteral(" (%1)").arg(n) + suffix;
    }
    return path;
}

bool Share::fromPhone(const QString &deviceId) const
{
    const DeviceRecord *device = m_service->store()->device(deviceId);
    return !device || device->type != QLatin1String("desktop");
}

QString Share::deviceName(const QString &deviceId) const
{
    const DeviceRecord *device = m_service->store()->device(deviceId);
    return device ? device->name : tr("Your phone");
}

void Share::onPacket(const QString &type, const QString &deviceId, const QString &body, qint64 packetId, bool hasPayload)
{
    if (type != QLatin1String("kdeconnect.share.request")) {
        return;
    }
    const QJsonObject object = QJsonDocument::fromJson(body.toUtf8()).object();
    if (hasPayload) {
        receiveFile(deviceId, safeName(object.value(QStringLiteral("filename")).toString(), tr("From your phone")), packetId,
                    object.value(QStringLiteral("kind")).toString() == QLatin1String("photo"));
        return;
    }
    const QString url = object.value(QStringLiteral("url")).toString();
    const QUrl parsed(url);
    if (!url.isEmpty() && parsed.isValid() && (parsed.scheme() == QLatin1String("https") || parsed.scheme() == QLatin1String("http"))) {
        notify(tr("%1 sent a link").arg(deviceName(deviceId)), parsed.toDisplayString().left(300).toHtmlEscaped(),
               {QStringLiteral("open-url"), tr("Open")}, parsed.toString());
        return;
    }
    const QString text = object.value(QStringLiteral("text")).toString().left(100000);
    if (!text.isEmpty()) {
        notify(tr("%1 sent some text").arg(deviceName(deviceId)), text.left(300).toHtmlEscaped(), {QStringLiteral("copy"), tr("Copy")}, text);
    }
}

void Share::receiveFile(const QString &deviceId, const QString &name, qint64 packetId, bool photo)
{
    QString directory = QStandardPaths::writableLocation(photo ? QStandardPaths::PicturesLocation : QStandardPaths::DownloadLocation);
    if (directory.isEmpty()) {
        directory = QDir::homePath();
    }
    if (photo) {
        directory += QLatin1Char('/') + safeName(deviceName(deviceId), tr("Phone"));
    }
    QDir().mkpath(directory);
    const QString path = freePath(directory, name);
    // Written beside its final name and renamed once whole, so a half
    // file never looks finished.
    auto *file = new QFile(path + QStringLiteral(".part"), this);
    if (!file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        delete file;
        return;
    }
    const QString from = deviceName(deviceId);
    const bool phone = fromPhone(deviceId);
    m_service->fetchPayload(deviceId, packetId, file, [this, file, path, from, photo, phone](bool ok, const QString &) {
        file->close();
        if (ok && photo && QFile::rename(file->fileName(), path)) {
            remember(path);
        } else if (photo) {
            // A photo that did not arrive is sent again with the next batch.
            file->remove();
        } else if (ok && QFile::rename(file->fileName(), path)) {
            remember(path);
            if (phone) {
                notify(tr("%1 sent %2").arg(from, QFileInfo(path).fileName()), tr("Saved in Downloads"),
                       {QStringLiteral("open-file"), tr("Open"), QStringLiteral("show-file"), tr("Show in folder")}, path);
            } else {
                // Between your own linked PCs a file just arrives.
                notify(tr("%1 from %2").arg(QFileInfo(path).fileName(), from), tr("Saved to Downloads"),
                       {QStringLiteral("open-file"), tr("Open"), QStringLiteral("show-file"), tr("Show in Files")}, path);
            }
        } else {
            file->remove();
            notify(tr("A file from %1 did not arrive").arg(from),
                   phone ? tr("The phone went out of reach. Send it again.") : tr("%1 went out of reach. Send it again.").arg(from), {}, QString());
        }
        file->deleteLater();
    });
}

void Share::remember(const QString &path)
{
    const QString list = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/wildos-link/received.json");
    QJsonArray items;
    QFile in(list);
    if (in.open(QIODevice::ReadOnly)) {
        items = QJsonDocument::fromJson(in.readAll()).array();
        in.close();
    }
    items.prepend(QJsonObject{{QStringLiteral("name"), QFileInfo(path).fileName()},
                              {QStringLiteral("path"), path},
                              {QStringLiteral("when"), QDateTime::currentMSecsSinceEpoch()}});
    while (items.size() > 20) {
        items.removeLast();
    }
    QSaveFile out(list);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(items).toJson(QJsonDocument::Compact));
        out.commit();
    }
}

void Share::notify(const QString &title, const QString &text, const QStringList &actions, const QString &target)
{
    QDBusInterface server(Server, ServerPath, Server);
    const QDBusReply<uint> reply = server.call(QStringLiteral("Notify"), tr("Phone"), 0u, QStringLiteral("phone"), title, text, actions,
                                               QVariantMap{{QStringLiteral("desktop-entry"), QStringLiteral("org.wildos.Settings")},
                                                           {QStringLiteral("x-wildos-link"), true}}, -1);
    if (reply.isValid() && !target.isEmpty()) {
        m_targets.insert(reply.value(), target);
    }
}

void Share::onActionInvoked(uint id, const QString &key)
{
    const QString target = m_targets.take(id);
    if (target.isEmpty()) {
        return;
    }
    if (key == QLatin1String("open-url") || key == QLatin1String("open-file")) {
        QProcess::startDetached(QStringLiteral("xdg-open"), {key == QLatin1String("open-file") ? QUrl::fromLocalFile(target).toString() : target});
    } else if (key == QLatin1String("show-file")) {
        QDBusInterface(QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"),
                       QStringLiteral("org.freedesktop.FileManager1"))
            .call(QDBus::NoBlock, QStringLiteral("ShowItems"), QStringList{QUrl::fromLocalFile(target).toString()}, QString());
    } else if (key == QLatin1String("copy")) {
        m_clipboard->copyHere(target);
    }
}

void Share::onClosed(uint id, uint)
{
    m_targets.remove(id);
}
