#pragma once

#include <KIO/CopyJob>
#include <kio/global.h>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QUrl>

#include <functional>
#include <memory>

class KJob;
class KJobUiDelegate;
namespace KIO
{
class FileCopyJob;
}

// Copying and moving that never loses a file.
//
// KIO's own move removes each source as soon as the worker says its copy
// went well, and the network share worker says so even when it wrote
// nothing: a file "replaced" by itself under a second address of the same
// share is emptied and then deleted. So a move that is not a plain rename
// is a copy here, and each source file is removed only once its copy is
// there at the size the source had before the copy began. A folder is
// removed only once everything in it has gone. A copy that fails part way
// is taken away again when there was nothing at that name before, so no
// empty or half written file is left behind under the real name.
class SafeTransfer : public QObject
{
    Q_OBJECT

public:
    // The sources go into the folder dest, or with as, the one source
    // becomes dest. The job starts on its own once control returns to the
    // event loop; the delegate answers its questions.
    SafeTransfer(const QList<QUrl> &sources, const QUrl &dest, bool as, bool move, KJobUiDelegate *delegate, QObject *parent = nullptr);

    KIO::CopyJob *job() const
    {
        return m_job;
    }

    // The transfer a copy job belongs to, if it is one of these.
    static SafeTransfer *of(KJob *job);
    // Asked when the copy is about to ask about a file it could not copy:
    // true when that was a link to a folder, which a network share cannot
    // hold. It is left where it is and reported once at the end instead.
    bool skipsLinkedFolder();

    // A move the system does by renaming, where nothing is copied: within
    // one local drive, or within one share or server under one address.
    static bool movesByRenaming(const QUrl &source, const QUrl &folder);
    // Whether dropping these on a folder of a server moves them, as within
    // a drive: they are on the same share (#515). Phones have no host in
    // their address, so two of them can't be told apart here and copy.
    static bool staysOnShare(const QList<QUrl> &sources, const QUrl &folder);
    // The parent of the first source that is in folder already, reached
    // under another address of the same server (by name and by IP address,
    // or with and without the user name that signing in adds). KIO sees
    // two places there and replacing a file with itself empties it.
    // Empty when no source could be.
    static QUrl otherAddress(const QList<QUrl> &sources, const QUrl &folder);
    // Whether the two folders are one, found by leaving a marker in the
    // first and looking for it through the second.
    static void samePlace(const QUrl &folder, const QUrl &other, QObject *context, const std::function<void(bool)> &done);

Q_SIGNALS:
    // Everything has settled: the copy, the checks and the tidying up.
    // kept lists the source files a move left where they were because
    // their copy failed or did not check out, linked the links to folders
    // that could not be copied; cancelled, when Cancel stopped it.
    void settled(const QList<QUrl> &kept, const QList<QUrl> &linked, bool cancelled);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // One go at copying one file. A name clash ends a go and, once
    // answered, starts another for the same source.
    struct Attempt {
        QUrl source;
        QUrl dest;
        // The source's size when the copy was listed, 0 when not known.
        KIO::filesize_t size = 0;
        // Something was at dest before this go: 1 yes, 0 no, -1 still
        // being looked up.
        int existed = -1;
        bool partExisted = false;
        bool ended = false;
        std::function<void()> whenKnown;
    };
    using Task = std::function<void(const std::function<void()> &done)>;

    void started(KIO::FileCopyJob *fileJob);
    void ended(const std::shared_ptr<Attempt> &attempt, int error);
    void copied(const QUrl &from, const QUrl &to, bool directory);
    void enqueue(const Task &task);
    void runNext();
    void finish();
    void tidyUp(const std::shared_ptr<Attempt> &attempt, const std::function<void()> &done);
    void moveOn(const QUrl &from, const QUrl &to, KIO::filesize_t size, const std::function<void()> &done);
    void removeDirs(const std::function<void()> &done);

    QPointer<KIO::CopyJob> m_job;
    bool m_move;
    bool m_copyEnded = false;
    bool m_cancelled = false;
    // Failed copies being taken away, outside the queue.
    int m_tidying = 0;
    bool m_busy = false;
    bool m_finished = false;
    QList<Task> m_tasks;
    std::shared_ptr<Attempt> m_active;
    std::shared_ptr<Attempt> m_last;
    QList<QUrl> m_linked;
    QHash<QUrl, KIO::filesize_t> m_sizes;
    QSet<QUrl> m_failed;
    QList<QUrl> m_kept;
    QList<QUrl> m_dirs;
};
