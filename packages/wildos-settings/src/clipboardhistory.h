#pragma once

#include <KConfigWatcher>
#include <KSharedConfig>
#include <QObject>
#include <QQmlEngine>

// System > Clipboard: whether the clipboard panel (Win+V, wildos-overlays)
// keeps a history. The choice lives in wildosclipboardrc [History], which
// the panel follows, and the panel can turn it on itself.
class ClipboardHistory : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool on READ on WRITE setOn NOTIFY changed)

public:
    explicit ClipboardHistory(QObject *parent = nullptr);

    bool on() const { return m_on; }
    void setOn(bool on);

    // The panel's own Clear all: pinned items stay.
    Q_INVOKABLE void clear();

Q_SIGNALS:
    void changed();

private:
    void read();

    KSharedConfig::Ptr m_config;
    KConfigWatcher::Ptr m_watcher;
    bool m_on = true;
};
