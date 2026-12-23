// Windows' notification area icons in the desktop's tray (#435), with no
// Windows: the orders are fed through the client's own signals, the test is
// the desktop's tray on a session bus of its own, and what the client would
// send Windows is caught here.

#include "client.h"
#include "rail.h"
#include "railwindow.h"
#include "tray.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include <freerdp/window.h>

namespace
{
class FakeClient : public Client
{
public:
    QStringList sent;

    void notifyEvent(quint32 window, quint32 icon, quint32 message) override
    {
        sent << QStringLiteral("%1/%2 %3").arg(window, 0, 16).arg(icon).arg(message, 0, 16);
    }
    void activate(quint32 id, bool active) override { sent << QStringLiteral("activate %1 %2").arg(id, 0, 16).arg(active); }
    void moveWindow(quint32 id, const QRect &frame) override
    {
        sent << QStringLiteral("move %1 %2x%3").arg(id, 0, 16).arg(frame.width()).arg(frame.height());
    }
    void sendMouse(quint16, int x, int y) override { sent << QStringLiteral("mouse %1,%2").arg(x).arg(y); }
    void sendKey(bool down, bool, quint32 code) override { sent << QStringLiteral("key %1 %2").arg(code, 0, 16).arg(down); }
};

// The desktop's tray.
class Watcher : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")

public:
    QStringList services;

public Q_SLOTS:
    void RegisterStatusNotifierItem(const QString &service) { services << service; }
};

TrayOrder added(quint32 window, quint32 icon, const QString &tip, quint32 version = 4)
{
    TrayOrder o;
    o.window = window;
    o.icon = icon;
    o.created = true;
    o.fields = WINDOW_ORDER_STATE_NEW | WINDOW_ORDER_FIELD_NOTIFY_TIP | WINDOW_ORDER_FIELD_NOTIFY_VERSION;
    o.tip = tip;
    o.version = version;
    o.image = QImage(2, 1, QImage::Format_ARGB32);
    o.image.setPixel(0, 0, 0xff112233);
    o.image.setPixel(1, 0, 0x00000000);
    return o;
}

const QString zima = QStringLiteral("C:\\Program Files\\ZimaClient\\zima.exe");
}

class TrayTest : public QObject
{
    Q_OBJECT

    Watcher m_tray;

    QVariant property(const QString &service, const char *name)
    {
        QDBusMessage get = QDBusMessage::createMethodCall(service, QStringLiteral("/StatusNotifierItem"),
                                                          QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
        get << QStringLiteral("org.kde.StatusNotifierItem") << QString::fromLatin1(name);
        return ask(get).value<QDBusVariant>().variant();
    }

    // Without blocking: the item answers from this same thread.
    QVariant ask(const QDBusMessage &message)
    {
        QDBusPendingCall call = QDBusConnection::sessionBus().asyncCall(message);
        QDBusPendingCallWatcher watcher(call);
        QSignalSpy done(&watcher, &QDBusPendingCallWatcher::finished);
        if (!watcher.isFinished()) {
            done.wait(3000);
        }
        if (watcher.isError()) {
            qWarning("%s", qPrintable(watcher.error().message()));
        }
        return watcher.reply().arguments().value(0);
    }

    void click(const QString &service, const QString &what, int x, int y)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(service, QStringLiteral("/StatusNotifierItem"),
                                                        QStringLiteral("org.kde.StatusNotifierItem"), what);
        m << x << y;
        ask(m);
    }

    bool onBus(const QString &service) { return QDBusConnection::sessionBus().interface()->isServiceRegistered(service); }

private Q_SLOTS:
    void initTestCase()
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        QVERIFY(bus.registerObject(QStringLiteral("/StatusNotifierWatcher"), &m_tray, QDBusConnection::ExportAllSlots));
        QVERIFY(bus.registerService(QStringLiteral("org.kde.StatusNotifierWatcher")));
    }

    void init() { m_tray.services.clear(); }

    // ZimaClient: a hidden window and a tray icon, nothing else.
    void iconComesAndGoes()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        Tray tray(&client, &rail);
        Q_EMIT client.trayChanged(added(0x1004e, 1, QStringLiteral("ZimaClient\nConnected")));
        Q_EMIT client.windowProcess(0x1004e, zima, QString(), 4242);
        QTRY_COMPARE(m_tray.services.size(), 1);
        const QString item = m_tray.services.first();
        QCOMPARE(property(item, "Id").toString(), QStringLiteral("windows-zima"));
        QCOMPARE(property(item, "Title").toString(), QStringLiteral("ZimaClient"));
        QCOMPARE(property(item, "Status").toString(), QStringLiteral("Active"));
        QCOMPARE(property(item, "IconName").toString(), QString());
        const auto pictures = qdbus_cast<TrayPictures>(property(item, "IconPixmap"));
        QCOMPARE(pictures.size(), 1);
        QCOMPARE(pictures[0].width, 2);
        QCOMPARE(pictures[0].argb, QByteArray::fromHex("ff11223300000000"));
        const auto tip = qdbus_cast<TrayTip>(property(item, "ToolTip"));
        QCOMPARE(tip.title, QStringLiteral("ZimaClient"));
        QCOMPARE(tip.text, QStringLiteral("Connected"));

        Q_EMIT client.trayRemoved(0x1004e, 1);
        QTRY_VERIFY(!onBus(item));
    }

    void clicksReachTheApp()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        rail.setLayout({Monitor{.name = QStringLiteral("a"), .logical = QRect(0, 0, 1920, 1080), .scale = 2.0, .rect = QRect(0, 0, 3840, 2160)}});
        Tray tray(&client, &rail);
        Q_EMIT client.trayChanged(added(0x20, 7, QStringLiteral("New")));
        Q_EMIT client.trayChanged(added(0x30, 1, QStringLiteral("Old"), 0));
        Q_EMIT client.windowProcess(0x20, zima, QString(), 1);
        Q_EMIT client.windowProcess(0x30, QStringLiteral("C:\\old.exe"), QString(), 2);
        QTRY_COMPARE(m_tray.services.size(), 2);
        click(m_tray.services[0], QStringLiteral("ContextMenu"), 1800, 1040);
        QCOMPARE(client.sent, QStringList({QStringLiteral("mouse 3600,2080"), QStringLiteral("20/7 204"), QStringLiteral("20/7 205"), QStringLiteral("20/7 7b")}));
        client.sent.clear();
        click(m_tray.services[0], QStringLiteral("Activate"), 0, 0);
        QCOMPARE(client.sent, QStringList({QStringLiteral("mouse 0,0"), QStringLiteral("20/7 201"), QStringLiteral("20/7 202"), QStringLiteral("20/7 400")}));
        client.sent.clear();
        // An icon from before Windows 2000's behaviour hears only the mouse,
        // and two clicks are a double click.
        click(m_tray.services[1], QStringLiteral("Activate"), 0, 0);
        click(m_tray.services[1], QStringLiteral("Activate"), 0, 0);
        QCOMPARE(client.sent, QStringList({QStringLiteral("mouse 0,0"), QStringLiteral("30/1 201"), QStringLiteral("30/1 202"),
                                           QStringLiteral("mouse 0,0"), QStringLiteral("30/1 203"), QStringLiteral("30/1 202")}));
    }

    void pausedWindowsIsWokenFirst()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        Tray tray(&client, &rail);
        QSignalSpy wake(&tray, &Tray::wakeWanted);
        Q_EMIT client.trayChanged(added(0x20, 1, QStringLiteral("Zima"), 0));
        Q_EMIT client.windowProcess(0x20, zima, QString(), 1);
        QTRY_COMPARE(m_tray.services.size(), 1);
        rail.setWindowsState(QStringLiteral("paused"));
        click(m_tray.services[0], QStringLiteral("Activate"), 0, 0);
        QCOMPARE(wake.size(), 1);
        QVERIFY(client.sent.isEmpty());
        rail.setWindowsState(QStringLiteral("running"));
        QTRY_COMPARE(client.sent, QStringList({QStringLiteral("20/1 201"), QStringLiteral("20/1 202")}));
    }

    void hiddenAndWindowsOwnIconsStayOut()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        Tray tray(&client, &rail);
        TrayOrder hidden = added(0x20, 1, QStringLiteral("Zima"));
        hidden.fields |= WINDOW_ORDER_FIELD_NOTIFY_STATE;
        hidden.state = 1;
        Q_EMIT client.trayChanged(hidden);
        Q_EMIT client.windowProcess(0x20, zima, QString(), 1);
        Q_EMIT client.trayChanged(added(0x30, 1, QStringLiteral("Windows Security")));
        Q_EMIT client.windowProcess(0x30, QStringLiteral("C:\\Windows\\System32\\SecurityHealthSystray.exe"), QString(), 2);
        QTest::qWait(1200);
        QVERIFY(m_tray.services.isEmpty());
        TrayOrder now;
        now.window = 0x20;
        now.icon = 1;
        now.fields = WINDOW_ORDER_FIELD_NOTIFY_STATE;
        Q_EMIT client.trayChanged(now);
        QTRY_COMPARE(m_tray.services.size(), 1);
    }

    // Windows names no program: the icon still comes, a moment later.
    void iconWithNoProgram()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        Tray tray(&client, &rail);
        Q_EMIT client.trayChanged(added(0x20, 1, QString()));
        QTRY_COMPARE_WITH_TIMEOUT(m_tray.services.size(), 1, 3000);
        QCOMPARE(property(m_tray.services[0], "Id").toString(), QStringLiteral("windows-app"));
        QVERIFY(!property(m_tray.services[0], "Title").toString().isEmpty());
    }

    void reconnectionDropsWhatIsGone()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        Tray tray(&client, &rail);
        Q_EMIT client.trayChanged(added(0x20, 1, QStringLiteral("Stays")));
        Q_EMIT client.trayChanged(added(0x30, 1, QStringLiteral("Goes")));
        Q_EMIT client.connectionBack();
        Q_EMIT client.trayChanged(added(0x20, 1, QStringLiteral("Stays")));
        Q_EMIT client.desktopSynced();
        QCOMPARE(tray.items().size(), 1);
        QCOMPARE(tray.items().first()->window(), 0x20u);
        tray.clear();
        QVERIFY(tray.items().isEmpty());
    }

    // The icon's menu belongs to no window here: it opens as one of its own,
    // where Windows has it, even with another app's window open.
    void menuOpensOnItsOwn()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        rail.setLayout({Monitor{.name = QStringLiteral("a"), .logical = QRect(0, 0, 1920, 1080), .scale = 1.0, .rect = QRect(0, 0, 1920, 1080)}});
        Q_EMIT client.desktopSynced();
        RailOrder other;
        other.id = 0x99;
        other.created = true;
        other.fields = WINDOW_ORDER_FIELD_STYLE | WINDOW_ORDER_FIELD_SHOW | WINDOW_ORDER_FIELD_WND_OFFSET | WINDOW_ORDER_FIELD_WND_SIZE;
        other.style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
        other.showState = 5;
        other.size = QSize(1920, 1040);
        Q_EMIT client.windowChanged(other);

        rail.trayClicked(0x20, QPoint(1700, 1050));
        RailOrder shadow = other;
        shadow.id = 0x40;
        shadow.style = WS_POPUP;
        shadow.exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        shadow.offset = QPoint(1504, 804);
        shadow.size = QSize(200, 240);
        Q_EMIT client.windowChanged(shadow);
        RailOrder menu = shadow;
        menu.id = 0x41;
        menu.exStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
        menu.offset = QPoint(1500, 800);
        menu.size = QSize(201, 241);
        Q_EMIT client.windowChanged(menu);
        RailWindow *w = rail.window(0x41);
        QVERIFY(w);
        QVERIFY(!w->isPopup());
        QVERIFY(w->isVisible());
        QVERIFY(!w->transientParent());
        const QJsonObject place = QJsonDocument::fromJson(rail.takePlace(w->appId(), 201, 241).toUtf8()).object();
        QCOMPARE(place.value(QStringLiteral("tray")).toBool(), true);
        QCOMPARE(place.value(QStringLiteral("x")).toInt(), 1500);
        QCOMPARE(place.value(QStringLiteral("y")).toInt(), 800);
        QVERIFY(!place.contains(QStringLiteral("key")));

        // Its submenu is an ordinary popup of it.
        RailOrder sub = menu;
        sub.id = 0x42;
        sub.offset = QPoint(1520, 820);
        sub.owner = 0x41;
        sub.fields |= WINDOW_ORDER_FIELD_OWNER;
        Q_EMIT client.windowChanged(sub);
        QVERIFY(rail.window(0x42));
        QVERIFY(rail.window(0x42)->isPopup());

        // Never made the active window in Windows, which would close it.
        client.sent.clear();
        rail.windowActivated(w, true);
        QVERIFY(client.sent.isEmpty());
        rail.windowActivated(w, false);
        QCOMPARE(client.sent, QStringList({QStringLiteral("activate 20 0")}));
        Q_EMIT client.windowDeleted(0x41);
        QVERIFY(!rail.window(0x41));
    }

    // ZimaClient's menu (#430) on an arranged desktop: 948x1008 is half of a
    // 1920x1080 screen between the gaps and the taskbar.
    void menuKeepsItsSizeOnAnArrangedDesktop()
    {
        FakeClient client;
        Rail rail(&client, 1.0);
        rail.setLayout({Monitor{.name = QStringLiteral("a"), .logical = QRect(0, 0, 1920, 1080), .scale = 1.0, .rect = QRect(0, 0, 1920, 1080)}});
        Q_EMIT client.desktopSynced();
        rail.trayClicked(0x20, QPoint(1700, 1050));
        RailOrder menu;
        menu.id = 0x41;
        menu.created = true;
        menu.fields = WINDOW_ORDER_FIELD_STYLE | WINDOW_ORDER_FIELD_SHOW | WINDOW_ORDER_FIELD_WND_OFFSET | WINDOW_ORDER_FIELD_WND_SIZE;
        menu.style = 0x80000000;
        menu.exStyle = 0x00080088;
        menu.showState = 5;
        menu.offset = QPoint(1552, 849);
        menu.size = QSize(148, 201);
        Q_EMIT client.windowChanged(menu);
        RailWindow *w = rail.window(0x41);
        QVERIFY(w);
        // Every layout, snap and maximise leaves out a window of one size.
        QCOMPARE(w->minimumSize(), QSize(148, 201));
        QCOMPARE(w->maximumSize(), QSize(148, 201));
        QCOMPARE(w->size(), QSize(148, 201));

        // One sized anyway never makes the menu that size in Windows.
        client.sent.clear();
        QResizeEvent sized(QSize(948, 1008), w->size());
        QCoreApplication::sendEvent(w, &sized);
        QVERIFY2(client.sent.isEmpty(), qPrintable(client.sent.join(u',')));

        // Windows' own limits for it change nothing, its new size does.
        Q_EMIT client.minMaxInfo(0x41, QSize(136, 39), QSize(1940, 1100));
        QCOMPARE(w->maximumSize(), QSize(148, 201));
        menu.created = false;
        menu.size = QSize(267, 146);
        Q_EMIT client.windowChanged(menu);
        QCOMPARE(w->minimumSize(), QSize(267, 146));
        QCOMPARE(w->maximumSize(), QSize(267, 146));
        QCOMPARE(w->size(), QSize(267, 146));

        // An app's window still follows the compositor.
        RailOrder app = menu;
        app.id = 0x99;
        app.created = true;
        app.style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
        app.exStyle = 0;
        app.size = QSize(800, 600);
        Q_EMIT client.windowChanged(app);
        client.sent.clear();
        QResizeEvent tiled(QSize(948, 1008), QSize(800, 600));
        QCoreApplication::sendEvent(rail.window(0x99), &tiled);
        QVERIFY(client.sent.contains(QStringLiteral("move 99 948x1008")));
    }
};

QTEST_MAIN(TrayTest)
#include "tray-test.moc"
