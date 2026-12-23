#include "crashguard.h"
#include "livepicture.h"
#include "rules.h"

#include <QDir>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using LiveRules::Now;
using LiveRules::Show;

class LiveWallpaperTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void decides_data()
    {
        QTest::addColumn<Now>("now");
        QTest::addColumn<Show>("show");
        QTest::newRow("on the desktop") << Now{} << Show::Playing;
        QTest::newRow("no graphics card") << Now{.software = true} << Show::Still;
        QTest::newRow("reduced motion") << Now{.reducedMotion = true} << Show::Still;
        QTest::newRow("splash") << Now{.splash = true} << Show::Unseen;
        QTest::newRow("locked") << Now{.locked = true} << Show::Unseen;
        QTest::newRow("screen off") << Now{.screenOff = true} << Show::Unseen;
        QTest::newRow("covered") << Now{.covered = true} << Show::Unseen;
        QTest::newRow("game") << Now{.gaming = true} << Show::Unseen;
        QTest::newRow("battery") << Now{.onBattery = true} << Show::Held;
        QTest::newRow("battery saver, plugged in") << Now{.powerSaver = true} << Show::Held;
        QTest::newRow("battery, switched off") << Now{.onBattery = true, .powerSaver = true, .pauseOnBattery = false} << Show::Playing;
        // Closing the video while it's covered matters more than holding its
        // frame.
        QTest::newRow("battery and covered") << Now{.covered = true, .onBattery = true} << Show::Unseen;
        QTest::newRow("no graphics card and locked") << Now{.software = true, .locked = true} << Show::Still;
    }

    void decides()
    {
        QFETCH(Now, now);
        QFETCH(Show, show);
        QCOMPARE(LiveRules::decide(now), show);
    }

    void covers()
    {
        const QRect screen(1920, 0, 1920, 1080);
        const QRect maximised(1920, 0, 1920, 1032);
        QVERIFY(!LiveRules::covered({}, screen));
        QVERIFY(!LiveRules::covered({maximised}, QRect()));
        QVERIFY(LiveRules::covered({screen}, screen));
        QVERIFY(LiveRules::covered({maximised}, screen));
        // The same window on the other screen.
        QVERIFY(!LiveRules::covered({maximised}, QRect(0, 0, 1920, 1080)));
        // Snapped side by side, at a fractional scale and with a gap that
        // shows the wallpaper.
        QVERIFY(LiveRules::covered({QRect(1920, 0, 960, 1032), QRect(2880, 0, 960, 1032)}, screen));
        QVERIFY(LiveRules::covered({QRect(1920, 0, 959, 1032), QRect(2880, 0, 960, 1032)}, screen));
        QVERIFY(!LiveRules::covered({QRect(1928, 8, 944, 1016), QRect(2888, 8, 944, 1016)}, screen));
        // Half the screen, and an ordinary window.
        QVERIFY(!LiveRules::covered({QRect(1920, 0, 960, 1032)}, screen));
        QVERIFY(!LiveRules::covered({QRect(2100, 100, 1200, 800)}, screen));
        // Three quarters with a corner left open.
        QVERIFY(!LiveRules::covered({QRect(1920, 0, 960, 1032), QRect(2880, 0, 960, 516)}, screen));
        // With a top bar as well.
        QVERIFY(LiveRules::covered({QRect(1920, 32, 1920, 1000)}, screen));
    }

    void crashes()
    {
        QTemporaryDir folder;
        const QString file = folder.filePath(QStringLiteral("note"));
        const QString video = QStringLiteral("/home/sam/Ocean.mp4");
        // Closed and opened again by one plasmashell, and by the next after
        // an ordinary end.
        QVERIFY(CrashGuard(file, 10).begin(video));
        QVERIFY(CrashGuard(file, 10).begin(video));
        CrashGuard(file, 10).end();
        QVERIFY(CrashGuard(file, 11).begin(video));
        // 11 went with the video open, then 12.
        QVERIFY(CrashGuard(file, 12).begin(video));
        QVERIFY(!CrashGuard(file, 13).begin(video));
        QVERIFY(!CrashGuard(file, 13).begin(video));
        QVERIFY(!CrashGuard(file, 14).begin(video));
        // Another video is not to blame.
        QVERIFY(CrashGuard(file, 14).begin(QStringLiteral("/home/sam/Rain.webm")));
    }

    void crashCountSurvivesAPause()
    {
        QTemporaryDir folder;
        const QString file = folder.filePath(QStringLiteral("note"));
        const QString video = QStringLiteral("/home/sam/Ocean.mp4");
        QVERIFY(CrashGuard(file, 10).begin(video));
        QVERIFY(CrashGuard(file, 11).begin(video));
        CrashGuard(file, 11).end();
        QVERIFY(CrashGuard(file, 11).begin(video));
        QVERIFY(!CrashGuard(file, 12).begin(video));
    }

    void pictures()
    {
        const QString video = QStringLiteral("/media/sam/USB/Sam's 100% #1.mp4");
        const QString key = LivePicture::keyFor(video, 1000, 5);
        QCOMPARE(key.size(), 16);
        QVERIFY(key != LivePicture::keyFor(video, 1001, 5));
        QVERIFY(key != LivePicture::keyFor(video, 1000, 6));

        const QString picture = LivePicture::pictureFor(key, video);
        QVERIFY(picture.startsWith(LivePicture::root() + QLatin1Char('/') + key));
        QVERIFY(picture.endsWith(QStringLiteral("/Sam's 100% #1.jpg")));
        QDir().mkpath(LivePicture::root() + QLatin1Char('/') + key);
        const QString link = LivePicture::root() + QLatin1Char('/') + key + QStringLiteral("/video");
        QFile::remove(link);
        QVERIFY(QFile::link(video, link));
        // The drive isn't there, and the link still says where it was.
        QCOMPARE(LivePicture::videoFor(picture), video);
        QCOMPARE(LivePicture::videoFor(QUrl::fromLocalFile(picture).toString()), video);
        QCOMPARE(LivePicture::videoFor(QStringLiteral("/usr/share/wallpapers/WildOS")), QString());
        QCOMPARE(LivePicture::videoFor(QString()), QString());

        const QString longName = QStringLiteral("/v/") + QString(82, QChar(0x20AC)) + QStringLiteral(".mp4");
        QVERIFY(LivePicture::pictureFor(key, longName).section(QLatin1Char('/'), -1).toUtf8().size() <= 255);
    }

    void tidies()
    {
        QCOMPARE(LivePicture::unused({QStringLiteral("aa11"), QStringLiteral("bb22"), QStringLiteral("cc33")},
                                     {"Image=file:///home/sam/.local/share/wildos/live-wallpapers/aa11/Ocean.jpg", "Dark=/x/cc33/Rain.jpg"}),
                 QStringList{QStringLiteral("bb22")});
    }

    void networks()
    {
        QVERIFY(LivePicture::networkFilesystem("cifs"));
        QVERIFY(LivePicture::networkFilesystem("fuse.sshfs"));
        QVERIFY(!LivePicture::networkFilesystem("btrfs"));
        QVERIFY(!LivePicture::networkFilesystem("fuseblk"));
        QVERIFY(!LivePicture::networkFilesystem("fuse.gocryptfs"));
    }
};

QTEST_GUILESS_MAIN(LiveWallpaperTest)
#include "livewallpapertest.moc"
