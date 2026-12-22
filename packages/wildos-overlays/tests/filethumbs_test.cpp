#include "filethumbs.h"

#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

// The pictures of copied files in the clipboard history: which files are
// read at all, and at what size.
class FileThumbsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void names()
    {
        QVERIFY(FileThumbs::isPicture(QStringLiteral("/a/holiday beach.JPG")));
        QVERIFY(FileThumbs::isPicture(QStringLiteral("/a/b.c/x.webp")));
        // Readers that start other programs or run scripts.
        QVERIFY(!FileThumbs::isPicture(QStringLiteral("/a/x.eps")));
        QVERIFY(!FileThumbs::isPicture(QStringLiteral("/a/x.svg")));
        QVERIFY(!FileThumbs::isPicture(QStringLiteral("/a/png")));
        QVERIFY(!FileThumbs::isPicture(QStringLiteral("/a/x.txt")));
    }

    void networkDrives()
    {
        const QByteArray mounts =
            "28 1 0:25 /@ / rw,relatime shared:1 - btrfs /dev/sda2 rw\n"
            "40 28 0:40 / /mnt/nas rw shared:2 - cifs //nas/share rw\n"
            "41 28 8:17 / /media/me/My\\040stick rw - fuseblk /dev/sdb1 rw\n"
            "42 28 0:42 / /home/me/cloud rw - fuse.rclone remote: rw\n"
            "43 40 8:33 / /mnt/nas/local rw - ext4 /dev/sdc1 rw\n";
        const auto remote = [&mounts](const char *path) {
            return FileThumbs::isRemote(QString::fromUtf8(path), mounts);
        };
        QVERIFY(!remote("/home/me/Pictures/a.png"));
        QVERIFY(remote("/mnt/nas/a.png"));
        QVERIFY(!remote("/mnt/nas2/a.png"));
        QVERIFY(!remote("/mnt/nas/local/a.png"));
        QVERIFY(!remote("/media/me/My stick/a.png"));
        QVERIFY(remote("/home/me/cloud/a.png"));
    }

    void reading()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath(QStringLiteral("Zürich 100%.png"));
        QImage picture(2000, 1000, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(path));
        QCOMPARE(FileThumbs::read(path, QSize(500, 0)).size(), QSize(500, 250));
        // Never larger than it is.
        QCOMPARE(FileThumbs::read(path, QSize(4000, 0)).size(), QSize(2000, 1000));
        QVERIFY(FileThumbs::read(folder.filePath(QStringLiteral("gone.png")), QSize()).isNull());
        QVERIFY(FileThumbs::read(folder.path(), QSize()).isNull());
        QVERIFY(FileThumbs::read(QStringLiteral("relative.png"), QSize()).isNull());

        const QString large = folder.filePath(QStringLiteral("large.png"));
        QVERIFY(QFile::copy(path, large));
        QVERIFY(QFile::resize(large, FileThumbs::maxBytes + 1));
        QVERIFY(FileThumbs::read(large, QSize(500, 0)).isNull());
    }
};

QTEST_GUILESS_MAIN(FileThumbsTest)
#include "filethumbs_test.moc"
