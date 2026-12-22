#pragma once

#include <QByteArray>
#include <QObject>
#include <QSet>

#include <functional>

class QTimer;
class Service;

// The shared clipboard: copy on one linked device and Paste gives it on the
// others; a copy that arrives shows a small "Copied on <device>" by the
// clock.
//
// The daemon has no display connection of its own. The clipboard panel,
// which runs in every session and sees the real clipboard with its types,
// reads and writes it for us (org.wildos.LinkedClipboard, described in
// wildos-overlays' linkedclipboard.h). It hands over only a text an app on
// this computer copied. A password, a code, a file and a text that came
// from another device are never handed over, so they cannot be sent on, and
// two computers cannot send one copy back and forth. No panel means nothing
// is shared.
//
// The clipboard is only read while a device is there to take it, with
// Shared clipboard on at both ends, and is not kept here.
class Clipboard : public QObject
{
    Q_OBJECT

public:
    explicit Clipboard(Service *service);

    // Puts a text from a linked device on this computer's clipboard, for a
    // Copy button on a notification. It goes to no other device. A secret
    // one (a one-time code) also stays out of the clipboard history and is
    // cleared after 30 seconds unless something else was copied.
    void copyHere(const QString &text, bool secret = false);

private Q_SLOTS:
    void onChanged();

private:
    void onPacket(const QString &type, const QString &deviceId, const QString &body);
    void share();
    void offer(const QString &deviceId);
    void read(const std::function<void(const QByteArray &text)> &then);
    void put(const QString &text, bool secret, qint64 when, const QString &copiedOn);
    bool send(const QString &deviceId, const QByteArray &text, qint64 timestamp);
    void showCopiedOn(const QString &deviceId);

    Service *m_service;
    QTimer *m_settle;
    // When what is on the clipboard was copied, by the clock of the device
    // it was copied on; 0 before anything was.
    qint64 m_changed = 0;
    // Goes up with every change, so an answer about an earlier clipboard is
    // known for one.
    quint64 m_turn = 0;
    // SHA-256 of the text last sent, and who has it: some programs announce
    // the same copy more than once.
    QByteArray m_sent;
    QSet<QString> m_sentTo;
    uint m_toast = 0;
};
