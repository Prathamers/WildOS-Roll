#pragma once

#include <QByteArray>
#include <QClipboard>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

// Advanced protection's "Clipboard forgets passwords" (clipboard_forget in
// /etc/wildos/advanced-protection, on unless it says off). Anything put on
// the clipboard marked x-kde-passwordManagerHint=secret, as password
// managers and Wild OS's own password boxes mark what they copy, is wiped
// 60 seconds later, if the clipboard still holds it then. Lives in the
// clipboard panel because that runs in every session from sign-in.
//
// It also remembers, for the clipboard shared with linked devices
// (LinkedClipboard), which texts were copied as a secret: isSecret takes the
// SHA-256 of a text and says yes for what is on the clipboard marked secret
// now, or was in the last few secret copies, whether or not wiping is
// switched on.
class SecretWiper : public QObject
{
    Q_OBJECT

public:
    explicit SecretWiper(QObject *parent = nullptr);

    bool isSecret(const QByteArray &textHash) const;

private:
    void readChoice();
    void clipboardChanged(QClipboard::Mode mode);
    void wipe();
    QByteArray fingerprint() const;

    QFileSystemWatcher m_watcher;
    QTimer m_timer;
    QByteArray m_secret;
    // SHA-256 of the text of recent secret copies, newest last.
    QList<QByteArray> m_secretTexts;
    bool m_on = true;
};
