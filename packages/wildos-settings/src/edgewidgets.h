#pragma once

#include <KConfigWatcher>
#include <KSharedConfig>
#include <QObject>
#include <QQmlEngine>

// Personalisation > Widgets: the widgets along the screen edges
// (wildos-edgewidgets). The choices live in wildosedgewidgetsrc [General],
// which the widgets app watches; switching them on or off also starts or
// stops its user service, which only runs while they are on.
class EdgeWidgets : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool installed READ installed CONSTANT)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    // "cards" or "bare".
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY changed)
    // "lively", a colour for each reading, or "theme", the accent for all.
    Q_PROPERTY(QString colours READ colours WRITE setColours NOTIFY changed)
    // Windows stop at the widgets instead of going over them.
    Q_PROPERTY(bool reserve READ reserve WRITE setReserve NOTIFY changed)

public:
    explicit EdgeWidgets(QObject *parent = nullptr);

    bool installed() const;
    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString style() const { return m_style; }
    void setStyle(const QString &style);
    QString colours() const { return m_colours; }
    void setColours(const QString &colours);
    bool reserve() const { return m_reserve; }
    void setReserve(bool on);

    // Turns them on if need be and shows every edge to drag widgets onto.
    Q_INVOKABLE void edit();

Q_SIGNALS:
    void changed();

private:
    void read();
    void write(const char *key, const QVariant &value);
    void startService(bool on);

    KSharedConfig::Ptr m_config;
    KConfigWatcher::Ptr m_watcher;
    bool m_enabled = false;
    QString m_style = QStringLiteral("cards");
    QString m_colours = QStringLiteral("lively");
    bool m_reserve = false;
};
