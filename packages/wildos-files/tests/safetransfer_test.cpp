#include "safetransfer.h"

#include <KIO/AskUserActionInterface>
#include <KIO/CopyJob>
#include <KJobUiDelegate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QTest>

// Answers as a person would: Replace every clash, Skip every failure.
class Answers : public KIO::AskUserActionInterface
{
public:
    explicit Answers(QObject *parent)
        : KIO::AskUserActionInterface(parent)
    {
    }
    void askUserRename(KJob *job, const QString &, const QUrl &, const QUrl &, KIO::RenameDialog_Options, KIO::filesize_t, KIO::filesize_t,
                       const QDateTime &, const QDateTime &, const QDateTime &, const QDateTime &) override
    {
        Q_EMIT askUserRenameResult(KIO::Result_OverwriteAll, QUrl(), job);
    }
    void askUserSkip(KJob *job, KIO::SkipDialog_Options, const QString &) override
    {
        // As Files' own asker does.
        if (auto transfer = SafeTransfer::of(job); transfer && transfer->skipsLinkedFolder()) {
            Q_EMIT askUserSkipResult(KIO::Result_Skip, job);
            return;
        }
        ++skips;
        Q_EMIT askUserSkipResult(KIO::Result_Skip, job);
    }
    void askUserDelete(const QList<QUrl> &, DeletionType, ConfirmationType, QWidget *) override
    {
    }
    void requestUserMessageBox(MessageDialogType, const QString &, const QString &, const QString &, const QString &, const QString &, const QString &,
                               const QString &, const QString &, QWidget *) override
    {
        Q_EMIT messageBoxResult(3);
    }
    void askIgnoreSslErrors(const QVariantMap &, QWidget *) override
    {
    }
    int skips = 0;
};

// The network share cases need a Samba share this test may write to,
// given as SAFETRANSFER_SMB (smb://user:password@host/share), the same
// share under a second address as SAFETRANSFER_SMB_ALIAS, and its folder
// on this machine as SAFETRANSFER_SMB_PATH. SAFETRANSFER_SMB_FULL is a
// share whose disk is full past its first 100000 bytes.
class SafeTransferTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    Answers *m_answers = nullptr;

    QString path(const QString &name) const
    {
        return m_dir.path() + QLatin1Char('/') + name;
    }

    static void write(const QString &file, qint64 size)
    {
        QDir().mkpath(QFileInfo(file).path());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QByteArray chunk(4096, 'x');
        for (qint64 done = 0; done < size; done += chunk.size()) {
            f.write(chunk.constData(), qMin<qint64>(chunk.size(), size - done));
        }
    }

    static qint64 size(const QString &file)
    {
        return QFileInfo(file).exists() ? QFileInfo(file).size() : -1;
    }

    static QString env(const char *name)
    {
        return qEnvironmentVariable(name);
    }

    static QUrl smb(const char *name, const QString &rest)
    {
        QUrl url(env(name));
        url.setPath(url.path() + QLatin1Char('/') + rest);
        return url;
    }

    QList<QUrl> m_linked;
    bool m_cancelled = false;

    // Runs a transfer to the end; cancelAfter (ms) stops it part way.
    QList<QUrl> run(const QList<QUrl> &sources, const QUrl &dest, bool move, int cancelAfter = -1)
    {
        auto delegate = new KJobUiDelegate(KJobUiDelegate::Flags{});
        m_answers = new Answers(delegate);
        auto transfer = new SafeTransfer(sources, dest, false, move, delegate);
        QSignalSpy settled(transfer, &SafeTransfer::settled);
        if (cancelAfter >= 0) {
            QPointer<KIO::CopyJob> job = transfer->job();
            QTimer::singleShot(cancelAfter, transfer, [job] {
                if (job) {
                    job->kill(KJob::EmitResult);
                }
            });
        }
        if (!settled.wait(120000)) {
            return {QUrl(QStringLiteral("timeout:"))};
        }
        m_linked = settled.constFirst().at(1).value<QList<QUrl>>();
        m_cancelled = settled.constFirst().at(2).toBool();
        return settled.constFirst().constFirst().value<QList<QUrl>>();
    }

    static int samePlace(const QUrl &a, const QUrl &b)
    {
        int answer = -1;
        QObject context;
        SafeTransfer::samePlace(a, b, &context, [&answer](bool same) {
            answer = same;
        });
        QDeadlineTimer deadline(30000);
        while (answer == -1 && !deadline.hasExpired()) {
            QTest::qWait(20);
        }
        return answer;
    }

    static QString smbPath(const QString &rest)
    {
        return env("SAFETRANSFER_SMB_PATH") + QLatin1Char('/') + rest;
    }

    static void clearShare()
    {
        QDir share(env("SAFETRANSFER_SMB_PATH"));
        for (const QString &entry : share.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
            QFileInfo(share.filePath(entry)).isDir() ? QDir(share.filePath(entry)).removeRecursively() : QFile::remove(share.filePath(entry));
        }
    }

private Q_SLOTS:
    void init()
    {
        QDir(m_dir.path()).removeRecursively();
        QDir().mkpath(m_dir.path());
    }

    void movesEverything()
    {
        write(path(QStringLiteral("from/F/a.bin")), 300000);
        write(path(QStringLiteral("from/F/sub/b.txt")), 3000);
        write(path(QStringLiteral("from/F/empty.txt")), 0);
        QDir().mkpath(path(QStringLiteral("to")));
        const auto kept = run({QUrl::fromLocalFile(path(QStringLiteral("from/F")))}, QUrl::fromLocalFile(path(QStringLiteral("to"))), true);
        QVERIFY(kept.isEmpty());
        QCOMPARE(size(path(QStringLiteral("to/F/a.bin"))), 300000);
        QCOMPARE(size(path(QStringLiteral("to/F/sub/b.txt"))), 3000);
        QCOMPARE(size(path(QStringLiteral("to/F/empty.txt"))), 0);
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("from/F"))));
    }

    void keepsWhatCouldNotMove()
    {
        if (::geteuid() == 0) {
            QSKIP("Folder permissions do not stop root");
        }
        write(path(QStringLiteral("from/F/a.bin")), 300000);
        write(path(QStringLiteral("from/F/locked/c.txt")), 9000);
        write(path(QStringLiteral("from/F/sub/b.txt")), 3000);
        QDir().mkpath(path(QStringLiteral("to/F/locked")));
        QFile::setPermissions(path(QStringLiteral("to/F/locked")), QFile::ReadOwner | QFile::ExeOwner);
        const auto kept = run({QUrl::fromLocalFile(path(QStringLiteral("from/F")))}, QUrl::fromLocalFile(path(QStringLiteral("to"))), true);
        QFile::setPermissions(path(QStringLiteral("to/F/locked")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QCOMPARE(kept, QList<QUrl>{QUrl::fromLocalFile(path(QStringLiteral("from/F/locked/c.txt")))});
        QCOMPARE(size(path(QStringLiteral("from/F/locked/c.txt"))), 9000);
        QCOMPARE(size(path(QStringLiteral("to/F/a.bin"))), 300000);
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("from/F/a.bin"))));
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("from/F/sub"))));
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("to/F/locked/c.txt"))));
    }

    void movesToShareKeepingRefusedNames()
    {
        if (env("SAFETRANSFER_SMB").isEmpty()) {
            QSKIP("No test share");
        }
        clearShare();
        write(path(QStringLiteral("from/F/a.bin")), 300000);
        write(path(QStringLiteral("from/F/bad:name.txt")), 6000);
        write(path(QStringLiteral("from/F/q?mark")), 10);
        const auto kept = run({QUrl::fromLocalFile(path(QStringLiteral("from/F")))}, smb("SAFETRANSFER_SMB", QString()), true);
        QCOMPARE(kept.size(), 2);
        QCOMPARE(size(smbPath(QStringLiteral("F/a.bin"))), 300000);
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("from/F/a.bin"))));
        QCOMPARE(size(path(QStringLiteral("from/F/bad:name.txt"))), 6000);
        QCOMPARE(size(path(QStringLiteral("from/F/q?mark"))), 10);
        QCOMPARE(QDir(smbPath(QStringLiteral("F"))).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("a.bin")});
    }

    void movesBetweenShares()
    {
        if (env("SAFETRANSFER_SMB_FULL").isEmpty()) {
            QSKIP("No second test share");
        }
        clearShare();
        write(smbPath(QStringLiteral("H/small.txt")), 3000);
        write(smbPath(QStringLiteral("H/sub/big.bin")), 300000);
        // The full share only takes the small file.
        const auto kept = run({smb("SAFETRANSFER_SMB", QStringLiteral("H"))}, smb("SAFETRANSFER_SMB_FULL", QString()), true);
        QCOMPARE(kept.size(), 1);
        QVERIFY(!QFileInfo::exists(smbPath(QStringLiteral("H/small.txt"))));
        QCOMPARE(size(smbPath(QStringLiteral("H/sub/big.bin"))), 300000);
        const QString full = env("SAFETRANSFER_SMB_FULL_PATH");
        QCOMPARE(size(full + QStringLiteral("/H/small.txt")), 3000);
        // No empty or half written file under the real name.
        QCOMPARE(size(full + QStringLiteral("/H/sub/big.bin")), -1);
        QDir(full + QStringLiteral("/H")).removeRecursively();
    }

    void copiesToFullShareLeaveNoEmptyFiles()
    {
        if (env("SAFETRANSFER_SMB_FULL").isEmpty()) {
            QSKIP("No second test share");
        }
        write(path(QStringLiteral("from/G/big.bin")), 300000);
        write(path(QStringLiteral("from/G/small.txt")), 3000);
        run({QUrl::fromLocalFile(path(QStringLiteral("from/G")))}, smb("SAFETRANSFER_SMB_FULL", QString()), false);
        const QString full = env("SAFETRANSFER_SMB_FULL_PATH");
        QCOMPARE(size(full + QStringLiteral("/G/small.txt")), 3000);
        QCOMPARE(QDir(full + QStringLiteral("/G")).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("small.txt")});
        QDir(full + QStringLiteral("/G")).removeRecursively();
    }

    void leavesFolderLinksWhereTheyAre()
    {
        if (env("SAFETRANSFER_SMB").isEmpty()) {
            QSKIP("No test share");
        }
        // As in vdu_controls: ddcutil_simulator_data/answer -> three_monitors.
        clearShare();
        write(path(QStringLiteral("from/V/data/three/detect")), 920);
        write(path(QStringLiteral("from/V/data/one/detect")), 318);
        QVERIFY(QFile::link(QStringLiteral("three"), path(QStringLiteral("from/V/data/answer"))));
        auto kept = run({QUrl::fromLocalFile(path(QStringLiteral("from/V")))}, smb("SAFETRANSFER_SMB", QString()), false);
        QVERIFY(kept.isEmpty());
        QCOMPARE(m_linked, QList<QUrl>{QUrl::fromLocalFile(path(QStringLiteral("from/V/data/answer")))});
        QCOMPARE(m_answers->skips, 0);
        // Again onto the copy already there, then as a move.
        run({QUrl::fromLocalFile(path(QStringLiteral("from/V")))}, smb("SAFETRANSFER_SMB", QString()), false);
        QCOMPARE(m_linked.size(), 1);
        kept = run({QUrl::fromLocalFile(path(QStringLiteral("from/V")))}, smb("SAFETRANSFER_SMB", QString()), true);
        QVERIFY(kept.isEmpty());
        QCOMPARE(m_linked.size(), 1);
        QCOMPARE(m_answers->skips, 0);
        QCOMPARE(size(smbPath(QStringLiteral("V/data/three/detect"))), 920);
        QVERIFY(QFileInfo(path(QStringLiteral("from/V/data/answer"))).isSymLink());
        QVERIFY(!QFileInfo::exists(path(QStringLiteral("from/V/data/three"))));
        QVERIFY(!QFileInfo::exists(smbPath(QStringLiteral("V/data/answer"))));
    }

    void cancelLeavesNoPartFile()
    {
        if (env("SAFETRANSFER_SMB").isEmpty()) {
            QSKIP("No test share");
        }
        clearShare();
        write(smbPath(QStringLiteral("big.bin")), 400000000);
        QDir().mkpath(path(QStringLiteral("to")));
        const auto kept = run({smb("SAFETRANSFER_SMB", QStringLiteral("big.bin"))}, QUrl::fromLocalFile(path(QStringLiteral("to"))), true, 60);
        QVERIFY(m_cancelled);
        QCOMPARE(size(smbPath(QStringLiteral("big.bin"))), 400000000);
        QCOMPARE(QDir(path(QStringLiteral("to"))).entryList(QDir::Files | QDir::Hidden), QStringList());
        Q_UNUSED(kept);
    }

    void dropsMoveWithinOneShare()
    {
        const QUrl folder(QStringLiteral("smb://nas/Films/New"));
        const QUrl item(QStringLiteral("smb://nas/Films/a.mkv"));
        QVERIFY(SafeTransfer::staysOnShare({item}, folder));
        QVERIFY(SafeTransfer::staysOnShare({QUrl(QStringLiteral("smb://NAS/films/a.mkv"))}, folder));
        QVERIFY(SafeTransfer::staysOnShare({QUrl(QStringLiteral("sftp://nas/home/a"))}, QUrl(QStringLiteral("sftp://nas/home/b"))));
        QVERIFY(!SafeTransfer::staysOnShare({}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({QUrl(QStringLiteral("smb://nas/Music/a.flac"))}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({item, QUrl(QStringLiteral("smb://nas/Music/a.flac"))}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({QUrl(QStringLiteral("smb://other/Films/a.mkv"))}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({QUrl(QStringLiteral("file:///home/a.mkv"))}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({QUrl(QStringLiteral("trash:/0-a"))}, folder));
        QVERIFY(!SafeTransfer::staysOnShare({QUrl(QStringLiteral("mtp:/Phone/Card/a"))}, QUrl(QStringLiteral("mtp:/Phone/Card/b"))));
    }

    void renamesOnlyWithinOneShare()
    {
        const QUrl item(QStringLiteral("smb://nas/Films/Old/a.mkv"));
        QVERIFY(SafeTransfer::movesByRenaming(item, QUrl(QStringLiteral("smb://nas/Films"))));
        QVERIFY(SafeTransfer::movesByRenaming(item, QUrl(QStringLiteral("smb://nas/Films/New"))));
        // The same folder name on another share.
        QVERIFY(!SafeTransfer::movesByRenaming(item, QUrl(QStringLiteral("smb://nas/Music/Old"))));
    }

    void findsTheSamePlaceUnderTwoAddresses()
    {
        if (env("SAFETRANSFER_SMB_ALIAS").isEmpty()) {
            QSKIP("No second address for the test share");
        }
        clearShare();
        write(smbPath(QStringLiteral("H/a.bin")), 300000);
        const QUrl item = smb("SAFETRANSFER_SMB", QStringLiteral("H/a.bin"));
        const QUrl alias = smb("SAFETRANSFER_SMB_ALIAS", QStringLiteral("H"));
        const QUrl other = SafeTransfer::otherAddress({item}, alias);
        QCOMPARE(other, smb("SAFETRANSFER_SMB", QStringLiteral("H")));
        QVERIFY(SafeTransfer::otherAddress({item}, smb("SAFETRANSFER_SMB", QStringLiteral("H"))).isEmpty());
        QVERIFY(!SafeTransfer::movesByRenaming(item, alias));

        QCOMPARE(samePlace(alias, other), 1);
        QDir().mkpath(smbPath(QStringLiteral("Other")));
        QCOMPARE(samePlace(smb("SAFETRANSFER_SMB_ALIAS", QStringLiteral("Other")), other), 0);
        // The marker is gone again.
        QCOMPARE(QDir(smbPath(QStringLiteral("H"))).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("a.bin")});
    }

    void neverDeletesWhatDidNotArrive()
    {
        if (env("SAFETRANSFER_SMB_ALIAS").isEmpty()) {
            QSKIP("No second address for the test share");
        }
        // Without the check above, "replacing" a file with itself under
        // the second address: the worker empties it and says it copied.
        // The move must at least not delete it as well.
        clearShare();
        write(smbPath(QStringLiteral("H/a.bin")), 300000);
        const auto kept = run({smb("SAFETRANSFER_SMB", QStringLiteral("H/a.bin"))}, smb("SAFETRANSFER_SMB_ALIAS", QStringLiteral("H")), true);
        QCOMPARE(kept.size(), 1);
        QVERIFY(QFileInfo::exists(smbPath(QStringLiteral("H/a.bin"))));
    }
};

QTEST_GUILESS_MAIN(SafeTransferTest)
#include "safetransfer_test.moc"
