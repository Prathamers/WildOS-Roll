#pragma once

#include <QClipboard>
#include <QDBusConnection>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QMimeData;
class SecretWiper;

// This computer's end of the clipboard shared between linked devices. The
// service that talks to them (wildos-link) has no display connection, and
// Klipper's D-Bus service is not there to ask: Plasma only runs it with its
// clipboard widget, which Wild OS has none of. The panel sees the real
// clipboard with its types, history on or off, so it is what decides here,
// in one place, what may leave.
//
// On org.wildos.clipboard /org/wildos/clipboard/Linked, interface
// org.wildos.LinkedClipboard:
//   Changed()                      the clipboard has changed. What it holds
//                                  is not in the signal, which anyone on
//                                  the bus hears.
//   Current() -> (ay text, s from) from is "app" with the text (UTF-8) when
//                                  an app on this computer put a text there
//                                  that may be shared, "device" while it
//                                  holds what Set put there, and empty for
//                                  everything else, without saying what.
//   Set(ay text, b secret) -> b    puts a linked device's text there. A
//                                  secret one is marked as passwords are,
//                                  so it stays out of the history, and is
//                                  cleared after 30 seconds if still there.
//
// Never handed out: anything marked x-kde-passwordManagerHint, a text the
// secret wiper lately saw copied as a secret, files (their paths mean
// nothing elsewhere), and whatever this process put on the clipboard
// itself. That last one is an item picked or put back from the history, an
// emoji on its way to an app, or a device's own text, which is what keeps
// two computers from sending one copy back and forth.
class LinkedClipboard : public QObject
{
    Q_OBJECT

public:
    // Longer than any sensible copy; more than this is a file.
    static constexpr int MaxBytes = 512 * 1024;

    explicit LinkedClipboard(SecretWiper *wiper, QObject *parent = nullptr);

    void exportOn(QDBusConnection bus);

    QByteArray current(QString *from) const;
    bool set(const QByteArray &text, bool secret);

Q_SIGNALS:
    void changed();

private:
    bool holds(const QMimeData *data) const;

    SecretWiper *m_wiper;
    // What Set last put there; the clipboard deletes it when replaced.
    QPointer<QMimeData> m_put;
    QTimer m_forget;
};
