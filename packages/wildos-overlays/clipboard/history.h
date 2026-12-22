#pragma once

#include <KConfigWatcher>

#include <QObject>
#include <QQmlEngine>
#include <QTimer>

// What the clipboard panel needs of Klipper's history beyond the model its
// QML module offers: whether a history is kept at all (Settings, System,
// Clipboard), putting an item back on the clipboard, and leaving nothing of
// removed items on disk. The model lives in this process and keeps its
// items in ~/.local/share/klipper, a database with a folder of data beside
// it, through the "klipper" database connection used here too.
class History : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY onChanged)

public:
    explicit History(QObject *parent = nullptr);

    bool on() const { return m_on; }
    void setOn(bool on);

    // Puts an item on the clipboard, all of it, before returning. Klipper
    // does so in its own time, which for a large picture was after Ctrl+V
    // had been pressed, drops anything over 16 MB, and does nothing for its
    // newest item even when a password is on the clipboard instead.
    // False when the item could not be read.
    Q_INVOKABLE bool copy(const QString &uuid);
    // The middle-click selection, if it still holds this text.
    Q_INVOKABLE void forgetSelection(const QString &text);
    // Some items have gone: soon, their traces go from the disk.
    Q_INVOKABLE void tidy();
    // Reads the choice again, should a change have gone unannounced.
    Q_INVOKABLE void readChoice();

Q_SIGNALS:
    void onChanged();

private:
    void sweep();
    QString dataFolder() const;

    KConfigWatcher::Ptr m_watcher;
    QTimer m_sweep;
    int m_busy = 0;
    bool m_on = true;
};
