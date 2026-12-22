#include "tray.h"
#include "rail.h"
#include "railwindow.h"

#include <KWindowSystem>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusServiceWatcher>
#include <QGuiApplication>
#include <QStyleHints>
#include <QTimer>
#include <QtEndian>

#include <freerdp/window.h>

namespace
{
const QString watcherService = QStringLiteral("org.kde.StatusNotifierWatcher");

// What a click on the icon is, as Windows tells the app that owns it.
constexpr quint32 contextMenu = 0x007B;
constexpr quint32 leftDown = 0x0201;
constexpr quint32 leftUp = 0x0202;
constexpr quint32 leftDouble = 0x0203;
constexpr quint32 rightDown = 0x0204;
constexpr quint32 rightUp = 0x0205;
constexpr quint32 selected = 0x0400;
// Icons from this version on are also told of the click by what it means.
constexpr quint32 meaningVersion = 3;

// The state of an icon the app has but does not want seen.
constexpr quint32 stateHidden = 1;

// How long an icon waits for Windows to name its program, which its place in
// the tray is remembered by.
constexpr int nameWaitMs = 1000;
// A click made while Windows was paused is not sent long after it.
constexpr int wakeWaitMs = 60000;

// Icons of Windows itself, for what Wild OS has its own tray for.
const QSet<QString> windowsOwn = {QStringLiteral("explorer.exe"), QStringLiteral("securityhealthsystray.exe")};

quint64 keyOf(quint32 window, quint32 icon)
{
    return (quint64(window) << 32) | icon;
}
}

QDBusArgument &operator<<(QDBusArgument &a, const TrayPicture &p)
{
    a.beginStructure();
    a << p.width << p.height << p.argb;
    a.endStructure();
    return a;
}

const QDBusArgument &operator>>(const QDBusArgument &a, TrayPicture &p)
{
    a.beginStructure();
    a >> p.width >> p.height >> p.argb;
    a.endStructure();
    return a;
}

QDBusArgument &operator<<(QDBusArgument &a, const TrayTip &t)
{
    a.beginStructure();
    a << t.icon << t.pictures << t.title << t.text;
    a.endStructure();
    return a;
}

const QDBusArgument &operator>>(const QDBusArgument &a, TrayTip &t)
{
    a.beginStructure();
    a >> t.icon >> t.pictures >> t.title >> t.text;
    a.endStructure();
    return a;
}

TrayItem::TrayItem(Tray *tray, quint32 window, quint32 icon)
    : QObject(tray)
    , m_tray(tray)
    , m_window(window)
    , m_icon(icon)
{
}

TrayItem::~TrayItem()
{
    unlist();
}

QString TrayItem::title() const
{
    // The tooltip's first line is the app's name in nearly every app; the
    // rest is what it is doing.
    if (const QString line = m_tip.section(u'\n', 0, 0).trimmed(); !line.isEmpty()) {
        return line;
    }
    const QString name = m_program.section(u'.', 0, -2);
    return name.isEmpty() ? QCoreApplication::translate("Rail", "Windows mode") : name;
}

TrayPictures TrayItem::iconPixmap() const
{
    if (m_image.isNull()) {
        return {};
    }
    QImage image = m_image.convertToFormat(QImage::Format_ARGB32);
    TrayPicture p;
    p.width = image.width();
    p.height = image.height();
    p.argb.resize(qsizetype(p.width) * p.height * 4);
    for (int y = 0; y < p.height; ++y) {
        qToBigEndian<quint32>(image.constScanLine(y), p.width, p.argb.data() + qsizetype(y) * p.width * 4);
    }
    return {p};
}

TrayTip TrayItem::toolTip() const
{
    return {QString(), {}, title(), m_tip.section(u'\n', 1).trimmed().toHtmlEscaped()};
}

void TrayItem::Activate(int x, int y)
{
    // The tray says a double click as two clicks. Many apps open on nothing
    // less, and Windows says one as down, up, double, up.
    const int interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
    const bool twice = m_lastClick.isValid() && m_lastClick.elapsed() < interval;
    if (twice) {
        m_lastClick.invalidate();
        m_tray->clicked(this, {leftDouble, leftUp}, QPoint(x, y));
        return;
    }
    m_lastClick.start();
    QList<quint32> messages{leftDown, leftUp};
    if (m_version >= meaningVersion) {
        messages << selected;
    }
    m_tray->clicked(this, messages, QPoint(x, y));
}

void TrayItem::ContextMenu(int x, int y)
{
    QList<quint32> messages{rightDown, rightUp};
    if (m_version >= meaningVersion) {
        messages << contextMenu;
    }
    m_tray->clicked(this, messages, QPoint(x, y));
}

void TrayItem::ProvideXdgActivationToken(const QString &token)
{
    KWindowSystem::setCurrentXdgActivationToken(token);
}

bool TrayItem::list(const QString &id)
{
    static int count = 0;
    const QString service = QStringLiteral("org.kde.StatusNotifierItem-%1-%2").arg(QCoreApplication::applicationPid()).arg(++count);
    QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, service);
    m_id = id;
    if (!bus.isConnected()
        || !bus.registerObject(QStringLiteral("/StatusNotifierItem"), this,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals | QDBusConnection::ExportAllProperties)
        || !bus.registerService(service)) {
        qWarning("wildos-rdp: the tray icon of %s could not go on the session bus", qPrintable(m_program));
        QDBusConnection::disconnectFromBus(service);
        return false;
    }
    m_service = service;
    announce();
    return true;
}

void TrayItem::announce()
{
    QDBusMessage call = QDBusMessage::createMethodCall(watcherService, QStringLiteral("/StatusNotifierWatcher"), watcherService,
                                                       QStringLiteral("RegisterStatusNotifierItem"));
    call << m_service;
    QDBusConnection(m_service).send(call);
}

void TrayItem::unlist()
{
    if (m_service.isEmpty()) {
        return;
    }
    QDBusConnection(m_service).unregisterObject(QStringLiteral("/StatusNotifierItem"));
    QDBusConnection::disconnectFromBus(m_service);
    m_service.clear();
}

Tray::Tray(Client *client, Rail *rail, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_rail(rail)
    , m_watcher(new QDBusServiceWatcher(watcherService, QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForRegistration, this))
{
    qDBusRegisterMetaType<TrayPicture>();
    qDBusRegisterMetaType<TrayPictures>();
    qDBusRegisterMetaType<TrayTip>();
    connect(client, &Client::trayChanged, this, &Tray::order);
    connect(client, &Client::trayRemoved, this, &Tray::removed);
    connect(client, &Client::windowProcess, this, [this](quint32 id, const QString &image) { named(id, image); });
    // After a reconnection Windows sends every icon again before it says its
    // sync is over; one it did not send has gone.
    connect(client, &Client::connectionBack, this, [this] {
        for (TrayItem *item : std::as_const(m_items)) {
            item->m_stale = true;
        }
    });
    connect(client, &Client::desktopSynced, this, [this] {
        const QList<quint64> keys = m_items.keys();
        for (quint64 key : keys) {
            if (m_items.value(key)->m_stale) {
                drop(key);
            }
        }
    });
    connect(rail, &Rail::windowsStateChanged, this, &Tray::sendWaiting);
    // The desktop's tray started again (a shell restart).
    connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] {
        for (TrayItem *item : std::as_const(m_items)) {
            if (item->listed()) {
                item->announce();
            }
        }
    });
}

Tray::~Tray()
{
    clear();
}

void Tray::clear()
{
    qDeleteAll(std::exchange(m_items, {}));
    m_waiting.reset();
}

void Tray::order(const TrayOrder &o)
{
    const quint64 key = keyOf(o.window, o.icon);
    TrayItem *item = m_items.value(key);
    if (!item) {
        if (!o.created) {
            return;
        }
        item = new TrayItem(this, o.window, o.icon);
        m_items.insert(key, item);
        m_client->requestProcess(o.window);
        QTimer::singleShot(nameWaitMs, item, [this, item] {
            if (!item->m_named) {
                item->m_named = true;
                show(item);
            }
        });
    }
    item->m_stale = false;
    if (o.fields & WINDOW_ORDER_FIELD_NOTIFY_VERSION) {
        item->m_version = o.version;
    }
    if (o.fields & WINDOW_ORDER_FIELD_NOTIFY_STATE) {
        item->m_hidden = o.state == stateHidden;
    }
    if ((o.fields & WINDOW_ORDER_FIELD_NOTIFY_TIP) && o.tip != item->m_tip) {
        item->m_tip = o.tip;
        Q_EMIT item->NewToolTip();
        Q_EMIT item->NewTitle();
    }
    if (!o.image.isNull()) {
        item->m_image = o.image;
        Q_EMIT item->NewIcon();
    }
    show(item);
}

void Tray::named(quint32 window, const QString &program)
{
    const QString exe = program.section(u'\\', -1).toLower();
    for (TrayItem *item : std::as_const(m_items)) {
        if (item->m_window == window && !item->m_named) {
            item->m_program = exe;
            item->m_named = true;
            show(item);
        }
    }
}

// Puts an icon in the desktop's tray, or takes it out when the app hides it.
void Tray::show(TrayItem *item)
{
    if (!item->m_named) {
        return;
    }
    if (item->m_hidden || windowsOwn.contains(item->m_program)) {
        item->unlist();
        return;
    }
    if (item->listed()) {
        return;
    }
    // The tray remembers by this id whether an icon is kept in view, so it
    // is the program's own, the same every time.
    const QString base = item->m_program.isEmpty() ? QStringLiteral("windows-app") : QStringLiteral("windows-") + item->m_program.section(u'.', 0, -2);
    QString id = base;
    auto taken = [this, item](const QString &name) {
        for (const TrayItem *other : std::as_const(m_items)) {
            if (other != item && other->listed() && other->m_id == name) {
                return true;
            }
        }
        return false;
    };
    for (int n = 2; taken(id); ++n) {
        id = base + u'-' + QString::number(n);
    }
    if (item->list(id)) {
        qInfo("wildos-rdp: tray icon %u of window %08x [%s] is in the tray as %s", item->m_icon, item->m_window, qPrintable(item->m_program),
              qPrintable(id));
    }
}

void Tray::removed(quint32 window, quint32 icon)
{
    drop(keyOf(window, icon));
}

void Tray::drop(quint64 key)
{
    if (TrayItem *item = m_items.take(key)) {
        // It may be in the middle of a click's D-Bus call.
        item->unlist();
        item->deleteLater();
    }
}

void Tray::clicked(TrayItem *item, const QList<quint32> &messages, const QPoint &at)
{
    m_waiting = std::make_unique<Click>(Click{item->m_window, item->m_icon, messages, at});
    m_waitingSince.start();
    if (m_rail->windowsPaused()) {
        Q_EMIT wakeWanted();
        return;
    }
    sendWaiting();
}

void Tray::sendWaiting()
{
    if (!m_waiting || m_rail->windowsPaused()) {
        return;
    }
    const std::unique_ptr<Click> click = std::move(m_waiting);
    if (m_waitingSince.elapsed() > wakeWaitMs || !m_items.contains(keyOf(click->window, click->icon))) {
        return;
    }
    m_rail->trayClicked(click->window, click->at);
    for (quint32 message : click->messages) {
        m_client->notifyEvent(click->window, click->icon, message);
    }
}
