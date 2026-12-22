/*
    SPDX-FileCopyrightText: 2026 Wild OS Developers <dev@wildos.io>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

// Autoscroll asking an app what a middle click is for, against a stand-in
// for WildOS.UI's side on a connection of its own. Run under
// dbus-run-session; wildos-ui's middleclick test has the other side.

#include "middleclicks.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QTest>

#include <optional>

using WildOS::MiddleClicks;

class FakeApp : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.AutoscrollApp")

public:
    int answer = 0;
    bool silent = false;
    QPointF asked;

public Q_SLOTS:
    int WantsMiddleClick(double x, double y)
    {
        asked = QPointF(x, y);
        setDelayedReply(silent);
        return answer;
    }
};

class MiddleClicksTest : public QObject
{
    Q_OBJECT

    const QString appBus = QStringLiteral("app");
    const QString path = QStringLiteral("/org/wildos/Autoscroll");
    static constexpr uint pid = 4321;

    void startApp(FakeApp *app)
    {
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, appBus);
        QVERIFY(bus.registerObject(path, app, QDBusConnection::ExportAllSlots));
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.wildos.Autoscroll"), path, QStringLiteral("org.wildos.Autoscroll"), QStringLiteral("AskApp"));
        call.setArguments({pid});
        bus.call(call, QDBus::NoBlock);
    }

    static std::optional<int> ask(MiddleClicks *clicks)
    {
        auto answer = std::make_shared<std::optional<int>>();
        clicks->ask(pid, QPointF(12.5, 40), [answer](MiddleClicks::Answer value) {
            *answer = value;
        });
        // Never before ask() has returned: KWin is still in the press.
        if (answer->has_value()) {
            return {};
        }
        (void)QTest::qWaitFor([answer] {
            return answer->has_value();
        }, MiddleClicks::answerTimeoutMs * 3);
        return *answer;
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (!QDBusConnection::sessionBus().isConnected()) {
            QSKIP("no session bus; run under dbus-run-session");
        }
    }

    void cleanup()
    {
        QDBusConnection::disconnectFromBus(appBus);
    }

    void answers()
    {
        MiddleClicks clicks(QDBusConnection::sessionBus());
        QVERIFY(!clicks.knows(pid));
        FakeApp app;
        startApp(&app);
        QTRY_VERIFY(clicks.knows(pid));
        for (int answer : {0, 1, 2}) {
            app.answer = answer;
            QCOMPARE(ask(&clicks), std::optional<int>(answer));
        }
        QCOMPARE(app.asked, QPointF(12.5, 40));
        // One from some later WildOS.UI.
        app.answer = 9;
        QCOMPARE(ask(&clicks), std::optional<int>(MiddleClicks::Scroll));
    }

    // A hung app scrolls rather than leaving the click in the air.
    void silentScrolls()
    {
        MiddleClicks clicks(QDBusConnection::sessionBus());
        FakeApp app;
        app.silent = true;
        startApp(&app);
        QTRY_VERIFY(clicks.knows(pid));
        QCOMPARE(ask(&clicks), std::optional<int>(MiddleClicks::Scroll));
    }

    // Its process number may be another app's next.
    void closedAppForgotten()
    {
        MiddleClicks clicks(QDBusConnection::sessionBus());
        FakeApp app;
        startApp(&app);
        QTRY_VERIFY(clicks.knows(pid));
        QDBusConnection::disconnectFromBus(appBus);
        QTRY_VERIFY(!clicks.knows(pid));
    }
};

QTEST_GUILESS_MAIN(MiddleClicksTest)
#include "middleclickstest.moc"
