// Rail's launch handling against RAIL orders as Windows sends them, with no
// Windows: the client never connects, and the orders, program names and
// pictures are fed to Rail through the client's own signals. Runs on the
// offscreen platform.

#include "client.h"
#include "rail.h"
#include "railwindow.h"

#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include <freerdp/window.h>

namespace
{
QStringList lines;

void capture(QtMsgType, const QMessageLogContext &, const QString &text)
{
    lines.append(text);
}

bool logged(const QString &part)
{
    for (const QString &l : std::as_const(lines)) {
        if (l.contains(part)) {
            return true;
        }
    }
    return false;
}

constexpr quint32 appStyle = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;

RailOrder created(quint32 id, quint32 show, QSize size, const QString &title = QStringLiteral("Mozilla Firefox"))
{
    RailOrder o;
    o.id = id;
    o.created = true;
    o.fields = WINDOW_ORDER_FIELD_STYLE | WINDOW_ORDER_FIELD_SHOW | WINDOW_ORDER_FIELD_TITLE | WINDOW_ORDER_FIELD_WND_OFFSET
               | WINDOW_ORDER_FIELD_WND_SIZE | WINDOW_ORDER_FIELD_OWNER;
    o.style = appStyle;
    o.showState = show;
    o.title = title;
    o.offset = QPoint(100, 100);
    o.size = size;
    return o;
}

RailOrder shown(quint32 id, quint32 show)
{
    RailOrder o;
    o.id = id;
    o.fields = WINDOW_ORDER_FIELD_SHOW;
    o.showState = show;
    return o;
}
}

class RailTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        lines.clear();
        qInstallMessageHandler(capture);
    }

    void cleanup()
    {
        // A window left open would reach for its test's Rail, gone by now.
        qDeleteAll(QGuiApplication::topLevelWindows());
        qInstallMessageHandler(nullptr);
    }

    // 16 Dec, 16:59: Firefox's first window takes the loading window, then
    // Firefox hides it before it draws and keeps its real window hidden.
    // The loading window waits again, finds the hidden window, asks Windows
    // to show it, and the launch is visible once that window has drawn.
    void firefoxHidesItsFirstWindow()
    {
        Client client;
        Rail rail(&client, 1.0);
        // The connection has sent the windows it had; Firefox's come after.
        Q_EMIT client.desktopSynced();
        QSignalSpy results(&rail, &Rail::launchResult);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-firefox"), QStringLiteral("Firefox"), QString(),
                                           QStringLiteral("C:\\Program Files\\Mozilla Firefox\\firefox.exe"), 0, QStringLiteral("ff1"),
                                           LaunchProgress::Opening);
        Q_EMIT client.windowChanged(created(0x2005a, 5, QSize(800, 600)));
        Q_EMIT client.windowProcess(0x2005a, QStringLiteral("C:\\Program Files\\Mozilla Firefox\\firefox.exe"), QString(), 8624);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
        QVERIFY(results.isEmpty());

        Q_EMIT client.windowChanged(shown(0x2005a, 0));
        QVERIFY(logged(QStringLiteral("waits again")));
        Q_EMIT client.windowDeleted(0x2005a);
        Q_EMIT client.windowChanged(created(0x8004e, 0, QSize(1618, 936)));
        Q_EMIT client.surfaceDamaged(0x8004e, 7, QRect(0, 0, 1618, 936), QSize(1618, 936));
        // The hidden window's program is asked for after the wait.
        QTest::qWait(3300);
        Q_EMIT client.windowProcess(0x8004e, QStringLiteral("C:\\Program Files\\Mozilla Firefox\\firefox.exe"), QString(), 8700);
        QTRY_VERIFY_WITH_TIMEOUT(logged(QStringLiteral("Windows keeps it hidden; asked Windows to show it; launch=ff1")), 3000);
        QVERIFY(results.isEmpty());

        // Windows shows it.
        Q_EMIT client.windowChanged(shown(0x8004e, 5));
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 6000);
        QCOMPARE(results[0][0].toString(), QStringLiteral("ff1"));
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
        QCOMPARE(results[0][3].toUInt(), 0x8004eu);
        RailWindow *w = rail.window(0x8004e);
        QVERIFY(w);
        QVERIFY(!w->loading());
    }

    // #396: Macrium Reflect's Reflect.exe asks to run ReflectBin.exe as
    // administrator and ends. ReflectBin's window, with no title yet, is the
    // launch's: it takes the loading window.
    void launcherStartsItsRealProgram()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-macrium-reflect"), QStringLiteral("Macrium Reflect"), QString(),
                                           QStringLiteral("C:\\Program Files\\Macrium\\Reflect\\Reflect.exe"), 0, QStringLiteral("mr1"),
                                           LaunchProgress::Opening);
        Q_EMIT client.windowChanged(created(0x70056, 5, QSize(1418, 737), QString()));
        Q_EMIT client.windowProcess(0x70056, QStringLiteral("C:\\Program Files\\Macrium\\Reflect\\ReflectBin.exe"), QString(), 9672);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
    }

    // A program in Windows' own folder is never taken for a launch of
    // another one there.
    void windowsFolderIsNoLaunchersHome()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), QStringLiteral("C:\\Windows\\notepad.exe"), 0,
                     QStringLiteral("n3"), LaunchProgress::Opening);
        Q_EMIT client.windowChanged(created(0x400aa, 5, QSize(900, 700), QStringLiteral("Calculator")));
        Q_EMIT client.windowProcess(0x400aa, QStringLiteral("C:\\Windows\\System32\\calc.exe"), QString(), 9100);
        QVERIFY(!logged(QStringLiteral("takes over loading window")));
    }

    // 17:00:29: a launch cancelled on its loading window, then the same app
    // opened again: the new launch's window is never closed on sight.
    void relaunchAfterCancel()
    {
        Client client;
        Rail rail(&client, 1.0);
        const QString notepad = QStringLiteral("C:\\Windows\\notepad.exe");
        const quint32 first = rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), notepad, 0, QStringLiteral("n1"));
        QSignalSpy results(&rail, &Rail::launchResult);
        rail.cancelledHere(first);
        QCOMPARE(results.size(), 1);
        QCOMPARE(results[0][2].toString(), QStringLiteral("cancelled"));

        rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), notepad, 500, QStringLiteral("n2"), LaunchProgress::Opening);
        Q_EMIT client.windowChanged(created(0x200fc, 5, QSize(900, 700), QStringLiteral("Untitled - Notepad")));
        Q_EMIT client.windowProcess(0x200fc, notepad, QString(), 8380);
        QVERIFY(logged(QStringLiteral("opened before loading window")));
        QVERIFY(!logged(QStringLiteral("closed without being shown")));
        QVERIFY(rail.window(0x200fc));
    }

    // A cancelled launch's window that comes with no new launch is still
    // closed unseen.
    void cancelledWindowStillClosed()
    {
        Client client;
        Rail rail(&client, 1.0);
        const QString notepad = QStringLiteral("C:\\Windows\\notepad.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), notepad);
        rail.cancelledHere(token);
        Q_EMIT client.windowChanged(created(0x300aa, 5, QSize(900, 700), QStringLiteral("Untitled - Notepad")));
        Q_EMIT client.windowProcess(0x300aa, notepad, QString(), 9000);
        QVERIFY(logged(QStringLiteral("closed without being shown")));
    }

    // The agent's cancel is not the person's: the app's window is not
    // closed for it.
    void agentCancelKeepsWindows()
    {
        Client client;
        Rail rail(&client, 1.0);
        const QString notepad = QStringLiteral("C:\\Windows\\notepad.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), notepad);
        QVERIFY(rail.cancel(token, QStringLiteral("cancelled")));
        Q_EMIT client.windowChanged(created(0x300ab, 5, QSize(900, 700), QStringLiteral("Untitled - Notepad")));
        Q_EMIT client.windowProcess(0x300ab, notepad, QString(), 9001);
        QVERIFY(!logged(QStringLiteral("closed without being shown")));
    }

    // The agent says the app ended: one result, "closed", and Try again
    // closes the window and asks the agent for a new launch.
    void endedThenRetry()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        QSignalSpy actions(&rail, &Rail::launchAction);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-paint"), QStringLiteral("Paint"), QString(), QStringLiteral("mspaint.exe"), 0,
                                           QStringLiteral("p1"), LaunchProgress::Opening);
        QVERIFY(rail.update(token, QStringLiteral("ended"), QString(), -1, QString()));
        QCOMPARE(results.size(), 1);
        QCOMPARE(results[0][2].toString(), QStringLiteral("closed"));
        QVERIFY(rail.loadingWindow(token)->loadingSlow());
        rail.retryRequested(token);
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions[0][1].toString(), QStringLiteral("retry"));
        QVERIFY(!rail.loadingWindow(token));
        QCOMPARE(results.size(), 1);
        QVERIFY(!rail.launchStage(QStringLiteral("p1"), LaunchProgress::Almost, 3, -1, {}));
    }

    // #320: OneDrive runs one copy, in the background. A second start hands
    // itself to that copy and ends; the copy opens the OneDrive folder in
    // File Explorer, another program's window, which the loading window
    // takes. Nothing says OneDrive closed.
    void handedStartTakesWhatTheCopyShows()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        QSignalSpy results(&rail, &Rail::launchResult);
        const QString oneDrive = QStringLiteral("C:\\Users\\wild\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-onedrive"), QStringLiteral("OneDrive"), QString(), oneDrive, 0,
                                           QStringLiteral("od1"), LaunchProgress::Opening);
        QVERIFY(rail.update(token, QStringLiteral("handed"), QString(), -1, QString()));
        QVERIFY(results.isEmpty());
        QVERIFY(rail.loadingWindow(token));
        QVERIFY(!rail.loadingWindow(token)->loadingSlow());
        QVERIFY(logged(QStringLiteral("handed the start to its copy already running")));

        Q_EMIT client.windowChanged(created(0x40040, 5, QSize(1100, 700), QStringLiteral("Personal - File Explorer")));
        Q_EMIT client.windowProcess(0x40040, QStringLiteral("C:\\Windows\\explorer.exe"), QString(), 6120);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
        Q_EMIT client.surfaceDamaged(0x40040, 4, QRect(0, 0, 1100, 700), QSize(1100, 700));
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 6000);
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
        QCOMPARE(results[0][3].toUInt(), 0x40040u);
    }

    // Without a handed start, another program's window is never the
    // loading window's.
    void otherProgramNotTakenUnlessHanded()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        const QString oneDrive = QStringLiteral("C:\\Users\\wild\\AppData\\Local\\Microsoft\\OneDrive\\OneDrive.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-onedrive"), QStringLiteral("OneDrive"), QString(), oneDrive, 0,
                                           QStringLiteral("od2"), LaunchProgress::Opening);
        Q_EMIT client.windowChanged(created(0x40041, 5, QSize(1100, 700), QStringLiteral("Personal - File Explorer")));
        Q_EMIT client.windowProcess(0x40041, QStringLiteral("C:\\Windows\\explorer.exe"), QString(), 6121);
        QVERIFY(!logged(QStringLiteral("takes over loading window %1").arg(token)));
        QVERIFY(rail.loadingWindow(token));
    }

    // The copy already running shows nothing new: the loading window goes
    // quietly after a moment, reported as handed, never as a failure.
    void handedStartWithNothingShownGoesQuietly()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        QSignalSpy results(&rail, &Rail::launchResult);
        const QString tray = QStringLiteral("C:\\Program Files\\Tray\\Tray.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-tray"), QStringLiteral("Tray"), QString(), tray, 0,
                                           QStringLiteral("tr1"), LaunchProgress::Opening);
        QVERIFY(rail.update(token, QStringLiteral("handed"), QString(), -1, QString()));
        QTest::qWait(3000);
        QVERIFY(results.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 9000);
        QCOMPARE(results[0][1].toString(), QStringLiteral("handed"));
        QVERIFY(!rail.loadingWindow(token));
    }

    // The copy's own window is already on screen: it comes forward and the
    // loading window goes at once.
    void handedStartToAWindowAlreadyOpen()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        QSignalSpy results(&rail, &Rail::launchResult);
        const QString signalExe = QStringLiteral("C:\\Users\\wild\\AppData\\Local\\Programs\\signal-desktop\\Signal.exe");
        Q_EMIT client.windowChanged(created(0x50050, 5, QSize(1000, 700), QStringLiteral("Signal")));
        Q_EMIT client.windowProcess(0x50050, signalExe, QString(), 7000);
        QTRY_VERIFY_WITH_TIMEOUT(rail.window(0x50050) && rail.window(0x50050)->isVisible(), 3000);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-signal"), QStringLiteral("Signal"), QString(), signalExe, 0,
                                           QStringLiteral("sg1"), LaunchProgress::Opening);
        QVERIFY(rail.update(token, QStringLiteral("handed"), QString(), -1, QString()));
        QVERIFY(!rail.loadingWindow(token));
        QCOMPARE(results.size(), 1);
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
        QCOMPARE(results[0][3].toUInt(), 0x50050u);
    }

    // #253: Affinity already running in Windows with no window. The agent
    // has the loading window ask; ending it and opening again goes back to
    // the agent as a launch action, and the loading window waits for the
    // app afresh. Nothing is ended or reported from here.
    void stuckCopyAsksFirst()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        QSignalSpy actions(&rail, &Rail::launchAction);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(),
                                           QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe"), 0, QStringLiteral("af1"),
                                           LaunchProgress::Opening);
        QVERIFY(!rail.launchStuck(QStringLiteral("nobody"), QStringLiteral("asking")));
        QVERIFY(rail.launchStuck(QStringLiteral("af1"), QStringLiteral("asking")));
        RailWindow *w = rail.loadingWindow(token);
        QVERIFY(w->loadingAsking());
        QVERIFY(w->loadingSlow());
        QVERIFY(logged(QStringLiteral("launch=af1 asks whether to end the copy of Affinity")));
        QCOMPARE(rail.launchesJson()[0].toObject().value(QStringLiteral("stuck")).toString(), QStringLiteral("asking"));

        rail.stuckChoice(token, QStringLiteral("end_and_reopen"));
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions[0][0].toString(), QStringLiteral("af1"));
        QCOMPARE(actions[0][1].toString(), QStringLiteral("end_and_reopen"));
        QVERIFY(!w->loadingAsking());
        QVERIFY(!w->loadingSlow());
        QCOMPARE(rail.launchesJson()[0].toObject().value(QStringLiteral("stuck")).toString(), QStringLiteral("ending"));
        // Only once.
        rail.stuckChoice(token, QStringLiteral("end_and_reopen"));
        QCOMPARE(actions.size(), 1);

        QVERIFY(rail.launchStuck(QStringLiteral("af1"), QStringLiteral("reopening")));
        QCOMPARE(rail.launchesJson()[0].toObject().value(QStringLiteral("stuck")).toString(), QString());
        QVERIFY(results.isEmpty());

        // Asked again, the person keeps waiting.
        QVERIFY(rail.launchStuck(QStringLiteral("af1"), QStringLiteral("asking")));
        rail.stuckChoice(token, QStringLiteral("keep_waiting"));
        QCOMPARE(actions.size(), 2);
        QCOMPARE(actions[1][1].toString(), QStringLiteral("keep_waiting"));
        QVERIFY(!w->loadingAsking());

        // The app's window comes: it takes the loading window as any would.
        Q_EMIT client.desktopSynced();
        Q_EMIT client.windowChanged(created(0x1a0b2c, 5, QSize(1400, 900), QStringLiteral("Affinity")));
        Q_EMIT client.windowProcess(0x1a0b2c, QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe"), QString(), 4120);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
    }

    // A copy that couldn't be ended: the loading window says so and offers
    // Try again; the agent records the result, not wildos-rdp.
    void stuckCopyNotEnded()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(),
                                           QStringLiteral("Affinity.exe"), 0, QStringLiteral("af2"), LaunchProgress::Opening);
        QVERIFY(rail.launchStuck(QStringLiteral("af2"), QStringLiteral("asking")));
        rail.stuckChoice(token, QStringLiteral("end_and_reopen"));
        QVERIFY(rail.launchStuck(QStringLiteral("af2"), QStringLiteral("not_ended")));
        RailWindow *w = rail.loadingWindow(token);
        QVERIFY(!w->loadingAsking());
        QVERIFY(w->loadingSlow());
        QVERIFY(results.isEmpty());
        // Over: it isn't asked again.
        QVERIFY(!rail.launchStuck(QStringLiteral("af2"), QStringLiteral("asking")));
    }

    // Stages from the agent and from what wildos-rdp sees itself.
    void stagesMoveOn()
    {
        Client client;
        Rail rail(&client, 1.0);
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-word"), QStringLiteral("Word"), QString(), QStringLiteral("winword.exe"), 0,
                                           QStringLiteral("w1"), LaunchProgress::Starting);
        rail.setCold(token);
        QVERIFY(rail.launchStage(QStringLiteral("w1"), LaunchProgress::Preparing, 20, 10, {{QStringLiteral("preparing"), 14}}));
        rail.advanceLaunches(LaunchProgress::SigningIn, true);
        QVERIFY(logged(QStringLiteral("launch=w1 stage signing_in (seen here)")));
        // Old news is ignored.
        QVERIFY(rail.launchStage(QStringLiteral("w1"), LaunchProgress::Preparing, 21, 9, {}));
        const QJsonArray launches = rail.launchesJson();
        QCOMPARE(launches.size(), 1);
        QCOMPARE(launches[0].toObject().value(QStringLiteral("stage")).toString(), QStringLiteral("signing_in"));
        QVERIFY(!rail.launchStage(QStringLiteral("unknown"), LaunchProgress::Almost, 1, -1, {}));
    }

    // Exiting with a launch under way says so.
    void closeAllReportsLost()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        rail.prepare(QStringLiteral("wildos-winmode-word"), QStringLiteral("Word"), QString(), QStringLiteral("winword.exe"), 0, QStringLiteral("w2"));
        rail.closeAll();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results[0][2].toString(), QStringLiteral("connection_lost"));
        QVERIFY(rail.idle());
    }
    // #237: the connection a launch was opened through ends, and the agent
    // starts a new one for it. Affinity's window is already open in Windows
    // by then, so it comes with the windows the new connection is sent
    // first; the launch's loading window takes it and the launch is visible.
    void handedOverLaunchTakesWindowAlreadyOpen()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        const QString affinity = QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(), affinity, 0,
                                           QStringLiteral("1178020b"), LaunchProgress::Opening);
        rail.setCold(token);
        rail.setReconnecting(token);
        QVERIFY(rail.launchesJson().at(0).toObject().value(QStringLiteral("reconnecting")).toBool());

        // Word was open before the launch: not Affinity's, so not taken.
        Q_EMIT client.windowChanged(created(0x10010, 5, QSize(900, 700), QStringLiteral("Document1 - Word")));
        Q_EMIT client.windowProcess(0x10010, QStringLiteral("C:\\Program Files\\Microsoft Office\\root\\Office16\\WINWORD.EXE"), QString(), 4100);
        QVERIFY(!logged(QStringLiteral("takes over loading window %1").arg(token)));

        Q_EMIT client.windowChanged(created(0x20020, 5, QSize(1400, 900), QStringLiteral("Affinity")));
        Q_EMIT client.windowProcess(0x20020, affinity, QString(), 7312);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
        Q_EMIT client.desktopSynced();
        Q_EMIT client.surfaceDamaged(0x20020, 3, QRect(0, 0, 1400, 900), QSize(1400, 900));
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 6000);
        QCOMPARE(results[0][0].toString(), QStringLiteral("1178020b"));
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
        QCOMPARE(results[0][3].toUInt(), 0x20020u);
    }

    // The connection's own app (not handed over) still never takes a window
    // that was open before it connected: another copy left open would.
    void coldLaunchLeavesWindowsAlreadyOpen()
    {
        Client client;
        Rail rail(&client, 1.0);
        const QString notepad = QStringLiteral("C:\\Windows\\notepad.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-notepad"), QStringLiteral("Notepad"), QString(), notepad, 0,
                                           QStringLiteral("n3"), LaunchProgress::SigningIn);
        rail.setCold(token);
        QVERIFY(!rail.launchesJson().at(0).toObject().value(QStringLiteral("reconnecting")).toBool());
        Q_EMIT client.windowChanged(created(0x30030, 5, QSize(900, 700), QStringLiteral("old.txt - Notepad")));
        Q_EMIT client.windowProcess(0x30030, notepad, QString(), 5000);
        QVERIFY(!logged(QStringLiteral("takes over loading window %1").arg(token)));
        QVERIFY(rail.loadingWindow(token));
    }

    // The connection ending says why for each launch still waiting.
    void connectionEndedSaysWhy()
    {
        Client client;
        Rail rail(&client, 1.0);
        QSignalSpy results(&rail, &Rail::launchResult);
        rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(), QStringLiteral("affinity.exe"), 0,
                     QStringLiteral("a1"), LaunchProgress::Opening);
        rail.connectionEnded(QStringLiteral("Windows ended it (ERRINFO_DISCONNECTED_BY_OTHERCONNECTION)"));
        QVERIFY(logged(QStringLiteral("launch=a1 the connection to Windows ended while it was waiting: Windows ended it (ERRINFO_DISCONNECTED_BY_OTHERCONNECTION)")));
        QCOMPARE(results.size(), 1);
        QCOMPARE(results[0][2].toString(), QStringLiteral("connection_lost"));
    }

    // Arranged desktops ask whether a window KWin maps is a loading window
    // and leave it out of the layout until it is the app's: each loading
    // window is named once, by app and size, and is done once handed over.
    void loadingWindowsNamedForLayouts()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        QSignalSpy done(&rail, &Rail::loadingDone);
        const QString notepad = QStringLiteral("C:\\Windows\\notepad.exe");
        const QString app = QStringLiteral("wildos-winmode-notepad");
        const quint32 first = rail.prepare(app, QStringLiteral("Notepad"), QString(), notepad, 0, QStringLiteral("n1"), LaunchProgress::Opening);
        const quint32 second = rail.prepare(app, QStringLiteral("Notepad"), QString(), notepad, 0, QStringLiteral("n2"), LaunchProgress::Opening);
        RailWindow *a = rail.loadingWindow(first);
        RailWindow *b = rail.loadingWindow(second);
        QVERIFY(a && b && a->isVisible() && b->isVisible());

        QCOMPARE(rail.loadingKey(QStringLiteral("wildos-winmode-paint"), a->width(), a->height()), quint64(0));
        const quint64 one = rail.loadingKey(app, a->width(), a->height());
        const quint64 two = rail.loadingKey(app, b->width(), b->height());
        QVERIFY(one && two && one != two);
        QVERIFY((one == a->placeKey() && two == b->placeKey()) || (one == b->placeKey() && two == a->placeKey()));

        // The second launch ends without its app: its window goes, and the
        // one left is named whatever size KWin gave it.
        QVERIFY(rail.cancel(second, QStringLiteral("cancelled")));
        QCOMPARE(rail.loadingKey(app, a->width() + 40, a->height() + 40), a->placeKey());

        // Notepad's window takes the first loading window over.
        Q_EMIT client.windowChanged(created(0x200fd, 5, a->size(), QStringLiteral("Untitled - Notepad")));
        Q_EMIT client.windowProcess(0x200fd, notepad, QString(), 8381);
        Q_EMIT client.surfaceDamaged(0x200fd, 3, QRect(QPoint(0, 0), a->size()), a->size());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 3000);
        QCOMPARE(done[0][0].toULongLong(), a->placeKey());
        QVERIFY(!a->loading());
        QCOMPARE(rail.loadingKey(app, a->width(), a->height()), quint64(0));
    }

    // Issue 202, 16 Dec: Affinity closed here, but Windows never closed it,
    // so it stayed open in Windows with nothing on screen. Opening it again
    // only brought that window forward in Windows; the launch counted as
    // opened while the window stayed hidden here. Now it comes back.
    void closedButStillOpenComesBack()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        const QString affinity = QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe");
        QSignalSpy stalled(&rail, &Rail::closeStalled);
        Q_EMIT client.windowChanged(created(0x500a1, 5, QSize(1400, 900), QStringLiteral("Affinity")));
        Q_EMIT client.windowProcess(0x500a1, affinity, QString(), 7120);
        RailWindow *w = rail.window(0x500a1);
        QVERIFY(w);
        QTRY_VERIFY_WITH_TIMEOUT(w->isVisible(), 2000);

        rail.closeRequested(w);
        QTRY_VERIFY_WITH_TIMEOUT(!w->isVisible(), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(stalled.size(), 1, 12000);
        QVERIFY(!w->isVisible());

        QSignalSpy results(&rail, &Rail::launchResult);
        rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(), affinity, 0, QStringLiteral("af1"),
                     LaunchProgress::Opening);
        QVERIFY(logged(QStringLiteral("its app is opened again, so it comes back")));
        QVERIFY(w->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 3000);
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
        QCOMPARE(results[0][3].toUInt(), 0x500a1u);
    }

    // The same, opened again soon after the close: Windows brings the
    // window it never closed forward, and it is shown rather than counted
    // as opened while hidden.
    void closedButBroughtForwardComesBack()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        const QString affinity = QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe");
        Q_EMIT client.windowChanged(created(0x500a2, 5, QSize(1400, 900), QStringLiteral("Affinity")));
        Q_EMIT client.windowProcess(0x500a2, affinity, QString(), 7121);
        RailWindow *w = rail.window(0x500a2);
        QVERIFY(w);
        QTRY_VERIFY_WITH_TIMEOUT(w->isVisible(), 2000);
        rail.closeRequested(w);
        QTRY_VERIFY_WITH_TIMEOUT(!w->isVisible(), 2000);

        QSignalSpy results(&rail, &Rail::launchResult);
        rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(), affinity, 0, QStringLiteral("af2"),
                     LaunchProgress::Opening);
        QVERIFY(!w->isVisible());
        Q_EMIT client.desktopChanged(0x500a2, true, {}, false);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 3000);
        QVERIFY(logged(QStringLiteral("still open in Windows, and brought forward; shown again")));
        QVERIFY(w->isVisible());
        QCOMPARE(results[0][1].toString(), QStringLiteral("visible"));
    }

    // #253, 17 Dec: Affinity's main window, borderless and see-through,
    // came as what looks like a popup beside no app window, and was never
    // shown; wild-guest listed it 38 s in and the loading window waited
    // ten minutes. Asked about the window Windows lists, the client says
    // which rule held it back, with the launch's id, and shows it as the
    // app's window, which takes the loading window.
    void listedWindowHeldBackAsPopupIsShown()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        const QString affinity = QStringLiteral("C:\\Program Files\\Affinity\\Affinity\\Affinity.exe");
        const quint32 token = rail.prepare(QStringLiteral("wildos-winmode-affinity"), QStringLiteral("Affinity"), QString(), affinity, 0,
                                           QStringLiteral("13a9f710"), LaunchProgress::Opening);
        RailOrder main = created(0x1a0b2c, 5, QSize(1400, 900), QStringLiteral("Affinity"));
        main.style = WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
        main.exStyle = WS_EX_LAYERED;
        Q_EMIT client.windowChanged(main);
        QVERIFY(logged(QStringLiteral("not shown: see-through popup beside an app window")));
        QVERIFY(!rail.window(0x1a0b2c));

        const QJsonObject guest{{QStringLiteral("app"), QStringLiteral("affinity")}, {QStringLiteral("width"), 1400},
                                {QStringLiteral("height"), 900}, {QStringLiteral("style"), qint64(main.style)},
                                {QStringLiteral("exstyle"), qint64(main.exStyle)}, {QStringLiteral("onscreen"), true}};
        const QJsonObject view = rail.showListed(QStringLiteral("13a9f710"), 0x1a0b2c, guest);
        QCOMPARE(view.value(QStringLiteral("here")).toString(), QStringLiteral("sent by Windows, not shown"));
        QVERIFY(view.value(QStringLiteral("why")).toString().startsWith(QStringLiteral("see-through popup")));
        QVERIFY(logged(QStringLiteral("launch=13a9f710 window 001a0b2c is on screen in Windows")));
        QVERIFY(logged(QStringLiteral("here: sent by Windows, not shown (see-through popup")));

        Q_EMIT client.windowProcess(0x1a0b2c, affinity, QString(), 5120);
        QVERIFY(logged(QStringLiteral("takes over loading window %1").arg(token)));
        RailWindow *w = rail.window(0x1a0b2c);
        QVERIFY(w);
        QVERIFY(!w->isPopup());
    }

    // A window Windows lists that the client was told is cloaked, and
    // never heard was uncloaked: shown, as Windows has it now.
    void listedWindowStillCloakedHereIsShown()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        Q_EMIT client.windowCloaked(0x30042, true);
        Q_EMIT client.windowChanged(created(0x30042, 5, QSize(1200, 800), QStringLiteral("Affinity")));
        QVERIFY(logged(QStringLiteral("not shown: cloaked by Windows")));
        QVERIFY(!rail.window(0x30042));

        const QJsonObject view = rail.showListed(QStringLiteral("c1"), 0x30042,
                                                 QJsonObject{{QStringLiteral("width"), 1200}, {QStringLiteral("height"), 800}});
        QCOMPARE(view.value(QStringLiteral("why")).toString(), QStringLiteral("cloaked by Windows"));
        QVERIFY(view.value(QStringLiteral("did")).toString().contains(QStringLiteral("taken as uncloaked")));
        QVERIFY(rail.window(0x30042));
    }

    // A window Windows lists but never sent: the timeline says so, and
    // Windows is asked to activate and restore it, which makes it send it.
    void listedWindowNeverSent()
    {
        Client client;
        Rail rail(&client, 1.0);
        const QJsonObject view = rail.showListed(QStringLiteral("n1"), 0x50066, QJsonObject{{QStringLiteral("onscreen"), false}});
        QCOMPARE(view.value(QStringLiteral("here")).toString(), QStringLiteral("never sent by Windows"));
        QCOMPARE(view.value(QStringLiteral("did")).toString(), QStringLiteral("asked Windows to activate and restore it"));
        QVERIFY(!view.value(QStringLiteral("shown")).toBool());
        QVERIFY(logged(QStringLiteral("launch=n1 window 00050066 is on screen in Windows")));
        QVERIFY(logged(QStringLiteral("off every monitor")));

        Q_EMIT client.windowChanged(created(0x50077, 5, QSize(800, 600)));
        Q_EMIT client.windowDeleted(0x50077);
        QCOMPARE(rail.showListed(QStringLiteral("n1"), 0x50077, {}).value(QStringLiteral("here")).toString(), QStringLiteral("deleted by Windows"));
    }

    // A menu that came before any window to belong to is shown once one
    // is on screen, instead of waiting for Windows to send it again.
    void waitingPopupShownWhenItsWindowComes()
    {
        Client client;
        Rail rail(&client, 1.0);
        Q_EMIT client.desktopSynced();
        RailOrder menu = created(0x60010, 5, QSize(200, 300), QString());
        menu.style = WS_POPUP;
        menu.exStyle = WS_EX_TOOLWINDOW;
        menu.offset = QPoint(150, 150);
        Q_EMIT client.windowChanged(menu);
        QVERIFY(logged(QStringLiteral("not shown: a popup with no window to belong to yet")));
        QVERIFY(!rail.window(0x60010));
        Q_EMIT client.windowChanged(created(0x60020, 5, QSize(800, 600), QStringLiteral("Untitled - Notepad")));
        QTRY_VERIFY_WITH_TIMEOUT(rail.window(0x60010), 3000);
        QVERIFY(rail.window(0x60010)->isPopup());
    }

    void splashAlpha()
    {
        // A splash screen: a solid picture in the middle, a soft shadow
        // fading out to nothing round it, as UpdateLayeredWindow draws it.
        QImage splash(40, 20, QImage::Format_ARGB32_Premultiplied);
        splash.fill(Qt::transparent);
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 40; ++x) {
                const int edge = std::min({x, y, 39 - x, 19 - y});
                const int a = edge >= 4 ? 0xff : edge * 0x30;
                splash.setPixel(x, y, qRgba(0, 0, 0, a));
            }
        }
        const auto alpha = [](const QImage &i, const QRegion &area, bool layered) {
            return RailWindow::alphaIn(i.constBits(), int(i.bytesPerLine()), area, layered);
        };
        const QRegion all(splash.rect());
        QCOMPARE(alpha(splash, all, true), RailWindow::Alpha::Shaped);
        QCOMPARE(alpha(splash, all, false), RailWindow::Alpha::Shaped);
        // Only its edge changed: still seen as shaped, from that alone.
        QCOMPARE(alpha(splash, QRegion(0, 0, 40, 2), true), RailWindow::Alpha::Shaped);
        // Halfway through fading in, nothing is fully solid yet.
        QImage fading = splash.copy();
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 40; ++x) {
                fading.setPixel(x, y, qRgba(0, 0, 0, qAlpha(splash.pixel(x, y)) / 2));
            }
        }
        QCOMPARE(alpha(fading, all, true), RailWindow::Alpha::Shaped);
        QCOMPARE(alpha(fading, all, false), RailWindow::Alpha::Unsure);
        // Before its first picture, or drawn by GDI: never see-through.
        QImage empty(40, 20, QImage::Format_ARGB32_Premultiplied);
        empty.fill(Qt::transparent);
        QCOMPARE(alpha(empty, all, true), RailWindow::Alpha::Unsure);
        QImage solid(40, 20, QImage::Format_ARGB32_Premultiplied);
        solid.fill(Qt::white);
        QCOMPARE(alpha(solid, all, true), RailWindow::Alpha::Unsure);
        // Its solid middle alone says nothing either.
        QCOMPARE(alpha(splash, QRegion(10, 8, 20, 4), true), RailWindow::Alpha::Unsure);
    }
};

QTEST_MAIN(RailTest)
#include "rail-test.moc"
