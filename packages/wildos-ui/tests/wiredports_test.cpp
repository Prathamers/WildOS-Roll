#include "wiredports.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// The cable ports against a made-up NetworkManager (mock_networkmanager.py)
// on a bus of its own. Needs python3-dbus, python3-gi and dbus-daemon.
class WiredPortsTest : public QObject
{
    Q_OBJECT

private:
    const QString board = QStringLiteral("D8:5E:D3:00:00:01");
    const QString dock = QStringLiteral("00:E0:4C:00:00:02");
    QTemporaryDir m_dir;
    QProcess m_bus;
    QProcess m_mock;
    WiredPorts *m_ports = nullptr;

    QString nm(const QStringList &words)
    {
        QProcess p;
        p.start(QStringLiteral("python3"), QStringList{QStringLiteral(MOCK_NM), QStringLiteral("test")} + words);
        p.waitForFinished();
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }

    QString sys(const QString &path, const QMap<QString, QByteArray> &files)
    {
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            const QString file = m_dir.filePath(path + QLatin1Char('/') + it.key());
            QDir().mkpath(file.section(QLatin1Char('/'), 0, -2));
            QFile f(file);
            f.open(QIODevice::WriteOnly);
            f.write(it.value());
        }
        return m_dir.filePath(path);
    }

    void addBoard() { nm({QStringLiteral("add"), QStringLiteral("eno1"), board, sys(QStringLiteral("devices/pci0/0000:05:00.0/net/eno1"), {{QStringLiteral("ifindex"), "2"}})}); }
    void addDock()
    {
        const QString hub = QStringLiteral("devices/pci0/usb2/2-1");
        sys(hub, {{QStringLiteral("idVendor"), "17ef"}, {QStringLiteral("removable"), "removable"}});
        sys(hub + QStringLiteral("/2-1.2"), {{QStringLiteral("idVendor"), "0bda"}, {QStringLiteral("removable"), "unknown"}});
        nm({QStringLiteral("add"), QStringLiteral("enx00e04c000002"), dock, sys(hub + QStringLiteral("/2-1.2/2-1.2:1.0/net/enx00e04c000002"), {{QStringLiteral("ifindex"), "3"}})});
    }
    QVariantMap port(const QString &interface) const
    {
        for (const QVariant &p : m_ports->ports()) {
            if (p.toMap().value(QStringLiteral("interface")) == interface) {
                return p.toMap();
            }
        }
        return {};
    }
    QString state(const QString &interface) const { return port(interface).value(QStringLiteral("state")).toString(); }
    const QString eno = QStringLiteral("eno1");
    const QString enx = QStringLiteral("enx00e04c000002");

private Q_SLOTS:
    void initTestCase()
    {
        const QString address = QStringLiteral("unix:path=") + m_dir.filePath(QStringLiteral("bus"));
        m_bus.start(QStringLiteral("dbus-daemon"), {QStringLiteral("--session"), QStringLiteral("--nofork"), QStringLiteral("--address=") + address});
        QTRY_VERIFY(QFile::exists(m_dir.filePath(QStringLiteral("bus"))));
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", address.toLatin1());
        QVERIFY(QFile::copy(QStringLiteral(MOCK_NM), m_dir.filePath(QStringLiteral("nmcli"))));
        QFile::setPermissions(m_dir.filePath(QStringLiteral("nmcli")), QFile::ReadOwner | QFile::ExeOwner);
        qputenv("PATH", QFile::encodeName(m_dir.path()) + ":/usr/bin:/bin");
    }

    void init()
    {
        m_mock.start(QStringLiteral("python3"), {QStringLiteral(MOCK_NM), QStringLiteral("serve")});
        QVERIFY(m_mock.waitForReadyRead());
    }

    void cleanup()
    {
        delete m_ports;
        m_ports = nullptr;
        m_mock.kill();
        m_mock.waitForFinished();
    }

    void cleanupTestCase()
    {
        m_bus.kill();
        m_bus.waitForFinished();
    }

    void nonePort()
    {
        m_ports = new WiredPorts;
        QTest::qWait(500);
        QCOMPARE(m_ports->count(), 0);
    }

    void offStaysOff()
    {
        addBoard();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        QCOMPARE(port(eno).value(QStringLiteral("title")).toString(), QStringLiteral("Built-in Ethernet"));
        QVERIFY(!port(eno).value(QStringLiteral("canPrefer")).toBool());

        m_ports->disconnectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("off"));
        nm({QStringLiteral("carrier"), eno, QStringLiteral("0")});
        nm({QStringLiteral("carrier"), eno, QStringLiteral("1")});
        nm({QStringLiteral("restart")});
        QTest::qWait(500);
        QCOMPARE(state(eno), QStringLiteral("off"));

        m_ports->connectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        nm({QStringLiteral("restart")});
        QTest::qWait(500);
        QCOMPARE(state(eno), QStringLiteral("connected"));
    }

    void cableOut()
    {
        addBoard();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        nm({QStringLiteral("carrier"), eno, QStringLiteral("0")});
        QTRY_COMPARE(state(eno), QStringLiteral("nocable"));
        QVERIFY(!port(eno).value(QStringLiteral("canConnect")).toBool());
        nm({QStringLiteral("carrier"), eno, QStringLiteral("1")});
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));

        // Off, and connected again with no cable: it waits for one.
        m_ports->disconnectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("off"));
        QTRY_VERIFY(m_ports->busy().isEmpty());
        nm({QStringLiteral("carrier"), eno, QStringLiteral("0")});
        QTest::qWait(300);
        QSignalSpy failed(m_ports, &WiredPorts::failed);
        m_ports->connectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("nocable"));
        QCOMPARE(failed.count(), 0);
        nm({QStringLiteral("carrier"), eno, QStringLiteral("1")});
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
    }

    void dockUnpluggedWhileOff()
    {
        addBoard();
        addDock();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(enx), QStringLiteral("connected"));
        QCOMPARE(port(enx).value(QStringLiteral("title")).toString(), QStringLiteral("Ethernet on a dock or hub"));
        m_ports->disconnectPort(enx);
        QTRY_COMPARE(state(enx), QStringLiteral("off"));
        nm({QStringLiteral("unplug"), enx});
        QTRY_COMPARE(m_ports->count(), 1);
        addDock();
        QTRY_COMPARE(m_ports->count(), 2);
        QTest::qWait(300);
        QCOMPARE(state(enx), QStringLiteral("off"));
        QCOMPARE(state(eno), QStringLiteral("connected"));
    }

    void oneFirst()
    {
        addBoard();
        addDock();
        nm({QStringLiteral("vpn")});
        m_ports = new WiredPorts;
        QTRY_VERIFY(port(eno).value(QStringLiteral("first")).toBool());
        QCOMPARE(m_ports->count(), 2);
        m_ports->useFirst(enx);
        QTRY_VERIFY(port(enx).value(QStringLiteral("first")).toBool());
        QTRY_VERIFY(m_ports->busy().isEmpty());
        // Behind a VPN's 50, ahead of the other port, which stays connected.
        QVERIFY(nm({QStringLiteral("show")}).contains(QStringLiteral(" 90")));
        QCOMPARE(state(eno), QStringLiteral("connected"));
        m_ports->useFirst(eno);
        QTRY_VERIFY(port(eno).value(QStringLiteral("first")).toBool());
        QTRY_VERIFY(m_ports->busy().isEmpty());
        QCOMPARE(nm({QStringLiteral("show")}).count(QStringLiteral(" 90")), 1);
    }

    // One saved connection that any port may use.
    void sharedConnection()
    {
        nm({QStringLiteral("profile"), QStringLiteral("Shared")});
        addBoard();
        addDock();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        QTRY_COMPARE(state(enx), QStringLiteral("ready"));
        m_ports->disconnectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("off"));
        QCOMPARE(state(enx), QStringLiteral("ready"));
        // The other port has it to itself from now on.
        nm({QStringLiteral("restart")});
        QTRY_COMPARE(state(enx), QStringLiteral("connected"));
        QVERIFY(nm({QStringLiteral("show")}).contains(QStringLiteral("enx00e04c000002 Shared")));
        QCOMPARE(state(eno), QStringLiteral("off"));
        QTRY_VERIFY(m_ports->busy().isEmpty());
        m_ports->connectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        QCOMPARE(state(enx), QStringLiteral("connected"));
    }

    // With one port it becomes that port's, so a dock plugged in later is
    // not off as well.
    void sharedConnectionOnePort()
    {
        nm({QStringLiteral("profile"), QStringLiteral("Shared")});
        addBoard();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        m_ports->disconnectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("off"));
        addDock();
        QTRY_COMPARE(state(enx), QStringLiteral("connected"));
        QCOMPARE(state(eno), QStringLiteral("off"));
    }

    // A guest may disconnect but not change what is saved: no password is
    // asked for, and nothing says it will last.
    void notAllowedToChange()
    {
        nm({QStringLiteral("may"), QStringLiteral("auth")});
        addBoard();
        m_ports = new WiredPorts;
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        QSignalSpy failed(m_ports, &WiredPorts::failed);
        m_ports->disconnectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("ready"));
        QVERIFY(!nm({QStringLiteral("log")}).contains(QStringLiteral("modify")));
        QTRY_VERIFY(m_ports->busy().isEmpty());
        m_ports->connectPort(eno);
        QTRY_COMPARE(state(eno), QStringLiteral("connected"));
        QCOMPARE(failed.count(), 0);
    }
};

QTEST_GUILESS_MAIN(WiredPortsTest)
#include "wiredports_test.moc"
