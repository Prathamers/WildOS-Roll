#include "summary.h"

#include <QTest>

class SummaryTest : public QObject
{
    Q_OBJECT

private:
    const QString about = QStringLiteral("Wild OS: 0.1 Beta 2\nKernel: 7.3.8\nModel: PC\nGraphics: Intel (i915)\nLanguage: nl_NL\n");
    const QString logs = QStringLiteral(
        "08:40:01  upowerd: value \"-nan\" of type 'gdouble' is invalid, error\n"
        "08:40:02  wpa_supplicant: wlp3s0: CTRL-EVENT-SSID-TEMP-DISABLED auth_failures=1 reason=CONN_FAILED\n"
        "08:40:03  systemd: Started app - [systemd-run] error handler.\n"
        "08:40:09  wpa_supplicant: wlp3s0: CTRL-EVENT-SSID-TEMP-DISABLED auth_failures=2 reason=CONN_FAILED\n"
        "08:41:00  kernel: Bluetooth: hci0: command 0x0c03 tx timeout\n"
        "08:42:00  systemd: app.service: Main process exited, code=dumped, status=11/SEGV\n"
        "== nmcli general\nnothing failed here\n");

private Q_SLOTS:
    void worstComesFirstAndRepeatsAreCounted()
    {
        const QString text = Summary::details(about, QString(), logs, 3000);
        QVERIFY(text.contains(QStringLiteral("Kernel: 7.3.8\nGraphics: Intel (i915)\n")));
        QVERIFY(!text.contains(QStringLiteral("Language")));
        const auto crash = text.indexOf(QStringLiteral("status=11/SEGV"));
        const auto kernel = text.indexOf(QStringLiteral("hci0"));
        const auto wifi = text.indexOf(QStringLiteral("CONN_FAILED (2 times)"));
        QVERIFY(crash > 0 && crash < kernel && kernel < wifi);
        QVERIFY(!text.contains(QStringLiteral("upowerd")) && !text.contains(QStringLiteral("nothing failed")) && !text.contains(QStringLiteral("Started app")));
    }

    void crashesSayWhatAndWhere()
    {
        const QString text = Summary::details(QString(),
                                              QStringLiteral("PID: 5 (wildos-files)\n        UID: 1000 ([user])\n     Signal: 11 (SEGV)\n"
                                                             "Hostname: [pc]\n#0  Foo::bar\n#1  main\n"),
                                              QString(), 3000);
        QVERIFY(text.contains(QStringLiteral("PID: 5 (wildos-files)\nSignal: 11 (SEGV)\n#0  Foo::bar\n#1  main\n")));
        QVERIFY(!text.contains(QStringLiteral("Hostname")));
    }

    void staysInsideItsBudgetAndItsBlock()
    {
        QString many;
        for (int i = 0; i < 300; ++i) {
            many += QStringLiteral("10:00:00  app%1x: failed ``` </details>\n").arg(QString(i, QLatin1Char('a')));
        }
        for (int budget : {0, 60, 500, 3000}) {
            const QString text = Summary::details(about, QString(), many, budget);
            QVERIFY(text.size() <= budget);
            QVERIFY(text.isEmpty() || text.count(QStringLiteral("```")) == 2);
        }
        QVERIFY(Summary::details(QString(), QString(), QString(), 3000).isEmpty());
    }
};

QTEST_GUILESS_MAIN(SummaryTest)
#include "summary_test.moc"
