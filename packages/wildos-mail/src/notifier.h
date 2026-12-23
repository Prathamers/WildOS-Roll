#pragma once

#include <QDBusMessage>
#include <QHash>
#include <QObject>
#include <QtQml/qqmlregistration.h>

// New mail notifications through the desktop's notification server, with
// Mark as read, Archive and a reply typed right in the notification
// (MailCalMsNotify). Choosing the notification itself opens the message.
class Notifier : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
    // Whether notifications carry on while Mail's window is closed
    // (wildos-mail --background).
    Q_PROPERTY(bool background MEMBER m_background NOTIFY backgroundChanged)

public:
    explicit Notifier(QObject *parent = nullptr);

Q_SIGNALS:
    void enabledChanged();
    void backgroundChanged();
    void openRequested(const QString &key);

private Q_SLOTS:
    void onNewMail(const QString &key, const QString &from, const QString &subject, const QString &preview);
    void onNewMailGroup(const QString &key, int count, const QString &senders);
    void onAction(uint id, const QString &action);
    void onReplied(uint id, const QString &text);
    void onClosed(uint id, uint reason);
    void onToken(uint id, const QString &token);

private:
    // Sends the notification and keeps which message it is for.
    void remember(const QDBusMessage &call, const QString &key);
    // Says a reply typed in a notification didn't go, and why.
    void notSent(const QString &key, const QString &why, const QString &text);
    void quickReply(const QString &key, const QString &text);
    QString keyFor(uint id) const;
    static QHash<uint, QString> readKeys();
    static void writeKeys(const QHash<uint, QString> &keys);

    QHash<uint, QString> m_keys;
    QHash<uint, QString> m_tokens;
    bool m_enabled = true;
    bool m_background = true;
};
