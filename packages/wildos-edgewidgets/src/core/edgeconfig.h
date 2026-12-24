#pragma once

#include <KConfigWatcher>
#include <KSharedConfig>
#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QVariantMap>

// ~/.config/wildosedgewidgetsrc, shared with Settings:
//
//   [General]            Enabled, Style (cards or bare), Colours (lively
//                        or theme), Reserve
//   [Display][<output>]  Top, Bottom, Left, Right: ordered widget ids;
//                        Sizes: <id>:small or <id>:large for each widget
//                        there that is not its regular size
//   [Widget][<id>]       each widget's own settings
//
// Settings writes [General] with KConfig::Notify and this follows it live.
// Layouts are kept per display by the output's name, so a laptop keeps one
// layout on its own screen and another on the monitor at the desk.
class EdgeConfig : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool bare READ bare NOTIFY settingsChanged)
    // A colour for each reading; off, everything is the theme's accent.
    Q_PROPERTY(bool lively READ lively NOTIFY settingsChanged)
    Q_PROPERTY(bool reserve READ reserve NOTIFY settingsChanged)

public:
    static EdgeConfig *instance();
    static EdgeConfig *create(QQmlEngine *, QJSEngine *);

    static bool readEnabled();

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool bare() const { return m_bare; }
    bool lively() const { return m_lively; }
    bool reserve() const { return m_reserve; }

    // { top: [ids], bottom: [ids], left: [ids], right: [ids],
    //   sizes: { id: "small" or "large" } }
    Q_INVOKABLE QVariantMap layout(const QString &display);
    Q_INVOKABLE void setLayout(const QString &display, const QVariantMap &layout);

    Q_INVOKABLE QVariant widgetSetting(const QString &id, const QString &key, const QVariant &fallback = QVariant()) const;
    Q_INVOKABLE void setWidgetSetting(const QString &id, const QString &key, const QVariant &value);

    // The first time widgets are turned on there is nothing saved for any
    // display; the main display then starts with the default stack.
    void seedFirstRun(const QString &display);

Q_SIGNALS:
    void settingsChanged();
    void layoutChanged(const QString &display);
    void widgetSettingChanged(const QString &id, const QString &key);

private:
    explicit EdgeConfig(QObject *parent = nullptr);
    void readGeneral();
    QVariantMap readLayout(const QString &display) const;
    void reread(const KConfigGroup &group, const QByteArrayList &names);

    KSharedConfig::Ptr m_config;
    KConfigWatcher::Ptr m_watcher;
    bool m_enabled = false;
    bool m_bare = false;
    bool m_lively = true;
    bool m_reserve = false;
    // What QML was last told, so a change written back by this process (or
    // a reread that changes nothing) never rebuilds a stack.
    QHash<QString, QVariantMap> m_layouts;
};
