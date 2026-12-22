#pragma once

#include "client.h"

#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>

#include <memory>

class QDBusServiceWatcher;
class Rail;
class Tray;

// The pictures and the tooltip as the tray's protocol has them.
struct TrayPicture {
    int width = 0;
    int height = 0;
    QByteArray argb;
};
using TrayPictures = QList<TrayPicture>;
struct TrayTip {
    QString icon;
    TrayPictures pictures;
    QString title;
    QString text;
};
QDBusArgument &operator<<(QDBusArgument &a, const TrayPicture &p);
const QDBusArgument &operator>>(const QDBusArgument &a, TrayPicture &p);
QDBusArgument &operator<<(QDBusArgument &a, const TrayTip &t);
const QDBusArgument &operator>>(const QDBusArgument &a, TrayTip &t);
Q_DECLARE_METATYPE(TrayPicture)
Q_DECLARE_METATYPE(TrayPictures)
Q_DECLARE_METATYPE(TrayTip)

// One Windows notification area icon as an org.kde.StatusNotifierItem, which
// the desktop's own tray shows. The tray only forgets an item when the
// connection it came from goes, so each has a connection of its own.
class TrayItem : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString Id READ id CONSTANT)
    Q_PROPERTY(QString Title READ title)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(int WindowId READ windowId CONSTANT)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(TrayPictures IconPixmap READ iconPixmap)
    Q_PROPERTY(TrayTip ToolTip READ toolTip)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)

public:
    TrayItem(Tray *tray, quint32 window, quint32 icon);
    ~TrayItem() override;

    QString category() const { return QStringLiteral("ApplicationStatus"); }
    QString id() const { return m_id; }
    QString title() const;
    QString status() const { return QStringLiteral("Active"); }
    int windowId() const { return 0; }
    // Only for an icon Windows sent no picture of.
    QString iconName() const { return m_image.isNull() ? QStringLiteral("wildos-windows-app") : QString(); }
    TrayPictures iconPixmap() const;
    TrayTip toolTip() const;
    bool itemIsMenu() const { return false; }

    quint32 window() const { return m_window; }
    quint32 icon() const { return m_icon; }
    bool listed() const { return !m_service.isEmpty(); }
    QString service() const { return m_service; }

public Q_SLOTS:
    void Activate(int x, int y);
    void ContextMenu(int x, int y);
    void SecondaryActivate(int, int) { }
    void Scroll(int, const QString &) { }
    // Sent just before a click, so what the app opens may come to the front.
    void ProvideXdgActivationToken(const QString &token);

Q_SIGNALS:
    void NewTitle();
    void NewIcon();
    void NewToolTip();

private:
    friend class Tray;
    bool list(const QString &id);
    void unlist();
    void announce();

    Tray *m_tray;
    quint32 m_window;
    quint32 m_icon;
    quint32 m_version = 0;
    bool m_hidden = false;
    // Not sent again yet since the connection came back.
    bool m_stale = false;
    // Its program is known, or has been waited for long enough.
    bool m_named = false;
    QString m_program;
    QString m_tip;
    QImage m_image;
    QString m_id;
    QString m_service;
    QElapsedTimer m_lastClick;
};

// Windows' notification area, icon by icon, in the desktop's tray (#435).
// Without it an app that lives there runs with nothing on screen to open or
// close it by.
class Tray : public QObject
{
    Q_OBJECT

public:
    Tray(Client *client, Rail *rail, QObject *parent = nullptr);
    ~Tray() override;

    // The connection ended: Windows' icons go with it.
    void clear();
    QList<TrayItem *> items() const { return m_items.values(); }

Q_SIGNALS:
    // An icon was clicked while Windows is paused: it has to run before the
    // app can hear of it.
    void wakeWanted();

private:
    friend class TrayItem;
    void order(const TrayOrder &order);
    void removed(quint32 window, quint32 icon);
    void named(quint32 window, const QString &program);
    void show(TrayItem *item);
    void drop(quint64 key);
    void clicked(TrayItem *item, const QList<quint32> &messages, const QPoint &at);
    void sendWaiting();

    Client *m_client;
    Rail *m_rail;
    QDBusServiceWatcher *m_watcher;
    QHash<quint64, TrayItem *> m_items;
    struct Click {
        quint32 window;
        quint32 icon;
        QList<quint32> messages;
        QPoint at;
    };
    // The last click made while Windows was paused, until it runs.
    std::unique_ptr<Click> m_waiting;
    QElapsedTimer m_waitingSince;
};
