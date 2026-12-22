#include "pcstate.h"

#include <QTemporaryDir>
#include <QTest>

// What Fix a problem says about broken states, from the files and answers
// they leave.
class PcStateTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;

    QString write(const QString &name, const QByteArray &text)
    {
        QFile file(m_dir.filePath(name));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(text);
        }
        return file.fileName();
    }

    static PcState::Answer answer(bool found, bool secure, bool date, bool plain, bool elsewhere)
    {
        return {found, secure, date, plain, elsewhere};
    }

private Q_SLOTS:
    void healthyPackages()
    {
        const auto found = PcState::packages(write(QStringLiteral("good"),
                                                   "Package: a\nStatus: install ok installed\n\n"
                                                   "Package: gone\nStatus: deinstall ok config-files\n"),
                                             m_dir.filePath(QStringLiteral("none")));
        QVERIFY(!found.interrupted());
        QVERIFY(found.held.isEmpty());
    }

    void cutOffPackages()
    {
        const auto found = PcState::packages(write(QStringLiteral("cut"),
                                                   "Package: a\nStatus: install ok unpacked\nArchitecture: amd64\n\n"
                                                   "Package: a\nStatus: install ok half-configured\nArchitecture: i386\n\n"
                                                   "Package: b\nStatus: install reinstreq half-installed\n\n"
                                                   "Package: c\nStatus: hold ok installed\n"),
                                             m_dir.path());
        QCOMPARE(found.unfinished, QStringList({QStringLiteral("a"), QStringLiteral("b")}));
        QCOMPARE(found.held, QStringList(QStringLiteral("c")));
        QVERIFY(!found.journal);
    }

    void unmergedJournal()
    {
        QVERIFY(QDir(m_dir.path()).mkdir(QStringLiteral("updates")));
        const QString good = write(QStringLiteral("good"), "Package: a\nStatus: install ok installed\n");
        // dpkg's own scratch file says nothing.
        write(QStringLiteral("updates/tmp.i"), "");
        QVERIFY(!PcState::packages(good, m_dir.filePath(QStringLiteral("updates"))).interrupted());
        write(QStringLiteral("updates/0003"), "");
        QVERIFY(PcState::packages(good, m_dir.filePath(QStringLiteral("updates"))).interrupted());
    }

    void locks()
    {
        const QString table = QStringLiteral(
            "1: POSIX  ADVISORY  WRITE 812 00:1b:9041 0 EOF\n"
            "1: -> POSIX  ADVISORY  WRITE 813 00:1b:77 0 EOF\n"
            "2: OFDLCK ADVISORY  READ -1 00:06:1029 0 EOF\n");
        QVERIFY(PcState::locked(table, {5, 9041}));
        QVERIFY(PcState::locked(table, {1029}));
        // Waiting for a lock is not holding it, and 904 is not 9041.
        QVERIFY(!PcState::locked(table, {77, 904, 812}));
    }

    void hosts()
    {
        const QString flatpak = QStringLiteral("[remote \"flathub\"]\nurl=https://dl.flathub.org/repo/\n");
        QCOMPARE(PcState::updateHosts(QStringLiteral("Types: deb\nURIs: https://deb.wildos.io/apt\n"), flatpak),
                 QStringList({QStringLiteral("deb.wildos.io"), QStringLiteral("dl.flathub.org")}));
        QVERIFY(PcState::updateHosts(QStringLiteral("URIs: tor+https://deb.wildos.io/apt\n"), QString()).isEmpty());
    }

    void verdicts_data()
    {
        QTest::addColumn<QList<PcState::Answer>>("answers");
        QTest::addColumn<bool>("dns");
        QTest::addColumn<QString>("verdict");
        const auto none = answer(false, false, false, false, false);
        const auto silent = answer(true, false, false, false, false);
        QTest::newRow("nothing to ask") << QList<PcState::Answer>{} << true << "unknown";
        QTest::newRow("one server down") << QList<PcState::Answer>{silent, answer(true, true, false, false, false)} << false << "online";
        QTest::newRow("portal") << QList<PcState::Answer>{answer(true, false, false, true, true), silent} << false << "portal";
        // A portal's own certificate is often out of date as well.
        QTest::newRow("portal, old certificate") << QList<PcState::Answer>{answer(true, false, true, true, true)} << false << "portal";
        QTest::newRow("clock") << QList<PcState::Answer>{answer(true, false, true, true, false)} << false << "clock";
        QTest::newRow("blocked") << QList<PcState::Answer>{silent, silent} << true << "blocked";
        QTest::newRow("names") << QList<PcState::Answer>{none, none} << true << "names";
        QTest::newRow("line") << QList<PcState::Answer>{none, none} << false << "line";
    }

    void verdicts()
    {
        QFETCH(QList<PcState::Answer>, answers);
        QFETCH(bool, dns);
        QTEST(PcState::verdict(answers, dns), "verdict");
    }

    void elsewhere()
    {
        const QString host = QStringLiteral("deb.wildos.io");
        QVERIFY(!PcState::answeredElsewhere(301, QStringLiteral("https://deb.wildos.io/"), host));
        QVERIFY(PcState::answeredElsewhere(302, QStringLiteral("http://10.0.0.1/login"), host));
        QVERIFY(PcState::answeredElsewhere(302, QStringLiteral("/login"), host));
        QVERIFY(PcState::answeredElsewhere(200, QString(), host));
        QVERIFY(PcState::answeredElsewhere(511, QString(), host));
        QVERIFY(!PcState::answeredElsewhere(503, QString(), host));
    }

    void routers()
    {
        QCOMPARE(PcState::routerAnswers(QStringLiteral("10.0.0.1 dev eth0 FAILED")), QStringLiteral("no"));
        QCOMPARE(PcState::routerAnswers(QStringLiteral("10.0.0.1 dev eth0 lladdr aa:bb:cc:dd:ee:ff STALE")), QStringLiteral("yes"));
        QCOMPARE(PcState::routerAnswers(QString()), QStringLiteral("unknown"));
    }
};

QTEST_GUILESS_MAIN(PcStateTest)
#include "pcstate_test.moc"
