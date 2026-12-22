// Autoscroll's question to an app, what a middle click at a place is for, put
// to a page of WildOS.UI controls over the bus as KWin's plugin does. The
// test stands in for the plugin, on a connection of its own. Run under
// dbus-run-session.

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusReply>
#include <QEnterEvent>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

namespace
{

const QString service = QStringLiteral("org.wildos.Autoscroll");
const QString path = QStringLiteral("/org/wildos/Autoscroll");

const char *page = R"(
import QtQuick
import QtQuick.Templates as T
import WildOS.UI as UI

Window {
    width: 900
    height: 700
    visible: true

    UI.TitleBar {
        objectName: "bar"
        width: parent.width

        UI.TabBar {
            width: 600
            y: 8
            UI.TabButton { objectName: "tab"; text: "One" }
            UI.TabButton { objectName: "tipTab"; text: "Two" }
        }
        UI.TextField { objectName: "search"; x: 620; y: 6; width: 150 }
    }

    UI.Tooltip { parent: Window.contentItem; x: 500; y: 300; visible: true; text: "A tip" }

    Flickable {
        objectName: "page"
        y: 50
        width: parent.width
        height: 650
        contentHeight: 3000

        // Either makes what it is on accept every button.
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ControlModifier
        }
        TapHandler { acceptedButtons: Qt.BackButton }

        T.AbstractButton {
            objectName: "place"
            width: 200
            height: 40
            TapHandler { acceptedButtons: Qt.MiddleButton | Qt.RightButton }
            UI.Label { objectName: "placeLabel"; text: "Downloads" }
        }
        UI.Button { objectName: "button"; y: 60; text: "Plain" }
        MouseArea { objectName: "leftOnly"; y: 120; width: 200; height: 40 }
        MouseArea { objectName: "folder"; y: 180; width: 200; height: 40; acceptedButtons: Qt.LeftButton | Qt.MiddleButton }
        MouseArea { objectName: "off"; y: 240; width: 200; height: 40; enabled: false; acceptedButtons: Qt.AllButtons }
        UI.TextField { objectName: "field"; y: 300; width: 200 }
        TextEdit { objectName: "text"; y: 360; width: 200; height: 40; readOnly: true; selectByMouse: true; text: "Words" }
        T.Pane { objectName: "pane"; y: 420; width: 200; height: 40 }
        Item { objectName: "pan"; y: 480; width: 200; height: 40; DragHandler { target: null; acceptedButtons: Qt.MiddleButton } }
    }
}
)";

}

class FakeAutoscroll : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.Autoscroll")

public:
    QString app;
    uint pid = 0;

public Q_SLOTS:
    void AskApp(uint appPid)
    {
        app = message().service();
        pid = appPid;
    }
};

class MiddleClickTest : public QObject
{
    Q_OBJECT

    QDBusConnection bus = QDBusConnection(QString());
    FakeAutoscroll kwin;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;

private Q_SLOTS:
    void initTestCase()
    {
        if (!QDBusConnection::sessionBus().isConnected()) {
            QSKIP("no session bus; run under dbus-run-session");
        }
        bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("kwin"));
        QVERIFY(bus.registerObject(path, &kwin, QDBusConnection::ExportAllSlots));
        engine.addImportPath(QStringLiteral(WILDOS_UI_QML_DIR));
        engine.loadData(page);
        QVERIFY(!engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        QVERIFY(QTest::qWaitForWindowExposed(window));
    }

    // The app is there first; it tells KWin about itself each time it starts.
    void announced()
    {
        QTest::qWait(100);
        QCOMPARE(kwin.pid, 0u);
        for (int i = 0; i < 2; ++i) {
            kwin.pid = 0;
            QVERIFY(bus.registerService(service));
            QTRY_COMPARE(kwin.pid, uint(QCoreApplication::applicationPid()));
            QVERIFY(bus.unregisterService(service));
        }
    }

    void wants_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("answer");
        QTest::newRow("tab") << "tab" << 1;
        QTest::newRow("tab, with a tooltip up") << "tipTab" << 1;
        QTest::newRow("empty title bar") << "bar" << 1;
        QTest::newRow("search box in the title bar") << "search" << 0;
        QTest::newRow("sidebar place") << "place" << 1;
        QTest::newRow("words on a place") << "placeLabel" << 1;
        QTest::newRow("folder") << "folder" << 1;
        QTest::newRow("plain button") << "button" << 0;
        QTest::newRow("left button only") << "leftOnly" << 0;
        QTest::newRow("disabled") << "off" << 0;
        QTest::newRow("text field") << "field" << 0;
        QTest::newRow("text to read") << "text" << 0;
        QTest::newRow("pane") << "pane" << 0;
        QTest::newRow("panning") << "pan" << 2;
        QTest::newRow("empty page") << "page" << 0;
    }

    void wants()
    {
        QFETCH(QString, name);
        QFETCH(int, answer);
        auto *item = window->findChild<QQuickItem *>(name);
        QVERIFY(item);
        // Clear of what stands on the two that fill the window's width.
        const QPointF at = item->mapToScene(item->width() > 800 ? QPointF(610, 20) : QPointF(item->width() / 2, item->height() / 2));
        QEnterEvent enter(at, at, at);
        QCoreApplication::sendEvent(window, &enter);
        QDBusMessage call = QDBusMessage::createMethodCall(kwin.app, path, QStringLiteral("org.wildos.AutoscrollApp"), QStringLiteral("WantsMiddleClick"));
        call.setArguments({at.x(), at.y()});
        const QDBusReply<int> reply = bus.call(call, QDBus::BlockWithGui, 2000);
        QVERIFY2(reply.isValid(), qPrintable(reply.error().message()));
        QCOMPARE(reply.value(), answer);
    }

    // And the click, once the app has it, closes the tab.
    void closesTab()
    {
        auto *tab = window->findChild<QQuickItem *>(QStringLiteral("tab"));
        QSignalSpy closed(tab, SIGNAL(closeRequested()));
        QTest::mouseClick(window, Qt::MiddleButton, {}, tab->mapToScene(QPointF(60, 17)).toPoint());
        QCOMPARE(closed.size(), 1);
    }
};

QTEST_MAIN(MiddleClickTest)
#include "middleclick_test.moc"
