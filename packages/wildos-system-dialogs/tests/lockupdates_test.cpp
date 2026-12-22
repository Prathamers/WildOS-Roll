#include "lockupdates.h"

#include <QTest>

// Every combination of what the line on the lock screen depends on, against
// the rules in plain words.
class LockUpdatesTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void everyCombination()
    {
        int seen[5] = {};
        for (int bits = 0; bits < (1 << 12); ++bits) {
            LockUpdates::State s;
            bool *const fields[] = {&s.held, &s.restartPending, &s.autoInstall, &s.checksOn, &s.online, &s.pluggedIn, &s.unmetered,
                                    &s.autoRestart, &s.outsideActiveHours, &s.nothingHoldsRestart, &s.sleeps, &s.installing};
            for (int i = 0; i < 12; ++i) {
                *fields[i] = bits & (1 << i);
            }
            const QString line = LockUpdates::line(s);
            const bool saysRestart = line == QLatin1String("restart") || line == QLatin1String("install-restart");
            const bool saysInstall = line == QLatin1String("install") || line == QLatin1String("install-restart");
            const QByteArray where = "combination " + QByteArray::number(bits);

            // "Ask me first" never promises a restart, nor do active hours,
            // a PC that sleeps or anything that holds the restart.
            if (!s.autoRestart || !s.outsideActiveHours || !s.nothingHoldsRestart || !s.pluggedIn || s.sleeps) {
                QVERIFY2(!saysRestart, where);
            }
            // Nothing says updates install unless they do.
            if (!s.autoInstall || !s.checksOn || !s.online || !s.pluggedIn || !s.unmetered || (s.sleeps && !s.installing)) {
                QVERIFY2(!saysInstall, where);
            }
            if (s.held) {
                QVERIFY2(line.isEmpty(), where);
            }
            QCOMPARE(line == QLatin1String("ready") || line == QLatin1String("restart"), !s.held && s.restartPending);

            const QStringList known{QString(), QStringLiteral("install"), QStringLiteral("install-restart"), QStringLiteral("restart"),
                                    QStringLiteral("ready")};
            QVERIFY2(known.contains(line), where);
            ++seen[known.indexOf(line)];
        }
        for (int count : seen) {
            QVERIFY(count > 0);
        }
    }

    // Nothing known promises nothing.
    void unknown() { QCOMPARE(LockUpdates::line({}), QString()); }

    // The settings in #441: installs by themselves, "Ask me first".
    void askFirst()
    {
        LockUpdates::State s;
        s.held = s.sleeps = false;
        s.autoInstall = s.checksOn = s.online = s.pluggedIn = s.unmetered = true;
        s.outsideActiveHours = s.nothingHoldsRestart = true;
        QCOMPARE(LockUpdates::line(s), QStringLiteral("install"));
        s.restartPending = true;
        QCOMPARE(LockUpdates::line(s), QStringLiteral("ready"));
        s.autoRestart = true;
        QCOMPARE(LockUpdates::line(s), QStringLiteral("restart"));
    }
};

QTEST_GUILESS_MAIN(LockUpdatesTest)
#include "lockupdates_test.moc"
