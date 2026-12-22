#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QQmlEngine>
#include <QVariantList>

// What the Windows apps page knows about the App Bridge: whether it is
// installed, whether it opens Windows programs (wildos-appbridgerc, [General]
// Enabled), and the apps early versions ran with Wine, each in a prefix under
// ~/.local/share/wildos/windows-apps/<name>. Nothing runs those any more; they
// are listed so their folders can be removed. Apps in Windows mode are in
// WindowsMode.
class WindowsApps : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool installed READ installed CONSTANT)
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)

public:
    explicit WindowsApps(QObject *parent = nullptr);

    bool installed() const;
    bool enabled() const;
    QVariantList apps() const { return m_apps; }

    Q_INVOKABLE void setEnabled(bool on);
    Q_INVOKABLE void reload();
    Q_INVOKABLE bool uninstall(const QString &name);

Q_SIGNALS:
    void settingsChanged();
    void appsChanged();

private:
    static QString root();
    void watch();

    QVariantList m_apps;
    QFileSystemWatcher m_watcher;
};
