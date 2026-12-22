#pragma once

#include <QHash>
#include <QObject>

class Clipboard;
class Service;

// What a linked phone shares with this computer (kdeconnect.share.request):
// a file lands in Downloads, a link or text arrives as a notification that
// opens or copies it. Nothing opens by itself.
class Share : public QObject
{
    Q_OBJECT

public:
    Share(Service *service, Clipboard *clipboard);

    // A name another device sends, made safe to save as: only ever a file
    // name, no folders, no hidden files.
    static QString safeName(const QString &name, const QString &fallback);
    // photo.jpg, then photo (2).jpg and so on, so nothing is overwritten.
    static QString freePath(const QString &directory, const QString &name);
    // Adds a file to received.json, which the taskbar's phone flyout lists.
    static void remember(const QString &path);

private Q_SLOTS:
    void onActionInvoked(uint id, const QString &key);
    void onClosed(uint id, uint reason);

private:
    void onPacket(const QString &type, const QString &deviceId, const QString &body, qint64 packetId, bool hasPayload);
    // photo: a new photo the phone sends by itself, which goes quietly into
    // Pictures/<phone name> rather than Downloads with a notification.
    void receiveFile(const QString &deviceId, const QString &name, qint64 packetId, bool photo);
    void notify(const QString &title, const QString &text, const QStringList &actions, const QString &target);
    QString deviceName(const QString &deviceId) const;
    bool fromPhone(const QString &deviceId) const;

    Service *m_service;
    Clipboard *m_clipboard;
    // Notification id to what its action opens, copies or shows.
    QHash<uint, QString> m_targets;
};
