#include "safetransfer.h"

#include <KIO/CopyJob>
#include <KIO/DeleteJob>
#include <KIO/FileCopyJob>
#include <KIO/SimpleJob>
#include <KIO/StatJob>
#include <KIO/StoredTransferJob>
#include <KJobUiDelegate>
#include <KLocalizedString>
#include <QChildEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include <algorithm>
#include <sys/stat.h>

namespace
{
// What is at an address right now.
struct Look {
    bool there = false;
    bool file = false;
    bool link = false;
    qint64 size = -1;
    // Local files only: which file it is, to tell one file under two names.
    dev_t device = 0;
    ino_t inode = 0;
};

void look(const QUrl &url, QObject *context, const std::function<void(const Look &)> &done)
{
    if (url.isLocalFile()) {
        Look found;
        const QByteArray path = QFile::encodeName(url.toLocalFile());
        struct stat st;
        if (::lstat(path.constData(), &st) == 0) {
            found.there = true;
            found.link = S_ISLNK(st.st_mode);
            if (::stat(path.constData(), &st) == 0) {
                found.file = S_ISREG(st.st_mode);
                found.size = st.st_size;
                found.device = st.st_dev;
                found.inode = st.st_ino;
            }
        }
        done(found);
        return;
    }
    auto job = KIO::stat(url, KIO::StatJob::SourceSide, KIO::StatBasic, KIO::HideProgressInfo);
    QObject::connect(job, &KJob::result, context, [job, done] {
        Look found;
        // Anything but a clear answer counts as nothing there, so nothing
        // is removed on a guess.
        if (!job->error()) {
            const KIO::UDSEntry entry = job->statResult();
            found.there = true;
            found.link = entry.isLink();
            found.file = (entry.numberValue(KIO::UDSEntry::UDS_FILE_TYPE) & S_IFMT) == S_IFREG;
            found.size = entry.numberValue(KIO::UDSEntry::UDS_SIZE, -1);
        }
        done(found);
    });
}

// Removes the file at url, if a plain file is there.
void removeFile(const QUrl &url, QObject *context, const std::function<void()> &done)
{
    look(url, context, [url, context, done](const Look &found) {
        if (!found.there || !found.file || found.link) {
            done();
            return;
        }
        if (url.isLocalFile()) {
            QFile::remove(url.toLocalFile());
            done();
            return;
        }
        auto job = KIO::file_delete(url, KIO::HideProgressInfo);
        QObject::connect(job, &KJob::result, context, [done] {
            done();
        });
    });
}

QUrl childUrl(const QUrl &folder, const QString &name)
{
    QUrl url = folder;
    url.setPath(folder.path() + (folder.path().endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + name);
    return url;
}

bool sameAddress(const QUrl &a, const QUrl &b)
{
    return a.scheme() == b.scheme() && a.host().compare(b.host(), Qt::CaseInsensitive) == 0 && a.port() == b.port() && a.userName() == b.userName();
}

// Network shares ignore case in names, as Windows does.
Qt::CaseSensitivity nameCase(const QUrl &url)
{
    return url.scheme() == QLatin1String("smb") ? Qt::CaseInsensitive : Qt::CaseSensitive;
}

bool samePath(const QUrl &a, const QUrl &b)
{
    return a.adjusted(QUrl::StripTrailingSlash).path().compare(b.adjusted(QUrl::StripTrailingSlash).path(), nameCase(a)) == 0;
}

QString shareOf(const QUrl &url)
{
    return url.path().section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty);
}

// A link to a folder on this PC: copied anywhere that cannot hold links,
// KIO tries to copy it as a file and fails.
bool linksToFolder(const QUrl &url)
{
    if (!url.isLocalFile()) {
        return false;
    }
    const QFileInfo info(url.toLocalFile());
    return info.isSymLink() && info.isDir();
}

int depth(const QUrl &url)
{
    return url.adjusted(QUrl::StripTrailingSlash).path().count(QLatin1Char('/'));
}
}

SafeTransfer::SafeTransfer(const QList<QUrl> &sources, const QUrl &dest, bool as, bool move, KJobUiDelegate *delegate, QObject *parent)
    : QObject(parent)
    , m_move(move)
{
    m_job = as ? KIO::copyAs(sources.constFirst(), dest) : KIO::copy(sources, dest);
    // The questions about name clashes still say this is a move.
    m_job->setProperty("wildosMove", move);
    m_job->setProperty("wildosSafeTransfer", QVariant::fromValue<QObject *>(this));
    if (delegate) {
        m_job->setUiDelegate(delegate);
    }
    // The progress window names the job from its description, which KIO
    // gives as "Copying"; this copy is a move.
    if (move) {
        connect(m_job, &KJob::description, this, [this](KJob *job, const QString &title, const QPair<QString, QString> &from, const QPair<QString, QString> &to) {
            static const QString copying = i18ndc("kio6", "@title job", "Copying");
            if (title == copying) {
                Q_EMIT job->description(job, i18ndc("kio6", "@title job", "Moving"), from, to);
            }
        });
    }
    // KIO makes each file's copy job a child of the whole copy: watching
    // for them gives each file's source size before it is written and
    // whether its copy failed.
    m_job->installEventFilter(this);
    connect(m_job, &KIO::CopyJob::copyingDone, this, [this](KIO::Job *, const QUrl &from, const QUrl &to, const QDateTime &, bool directory, bool) {
        copied(from, to, directory);
    });
    connect(m_job, &KIO::CopyJob::copyingLinkDone, this, [this](KIO::Job *, const QUrl &from, const QString &, const QUrl &to) {
        m_failed.remove(from);
        if (!m_move) {
            return;
        }
        enqueue([this, from, to](const std::function<void()> &done) {
            look(to, this, [this, from, done](const Look &copy) {
                if (!copy.link) {
                    m_kept.append(from);
                    done();
                    return;
                }
                auto job = KIO::file_delete(from, KIO::HideProgressInfo);
                connect(job, &KJob::result, this, [this, job, from, done] {
                    if (job->error()) {
                        m_kept.append(from);
                    }
                    done();
                });
            });
        });
    });
    connect(m_job, &KJob::result, this, [this](KJob *job) {
        m_copyEnded = true;
        m_cancelled = job->error() == KIO::ERR_USER_CANCELED || job->error() == KJob::KilledJobError;
        // A copy stopped part way (Cancel) ends its file's job without a
        // result of its own.
        if (const auto active = m_active; active && !active->ended) {
            ended(active, KIO::ERR_USER_CANCELED);
        }
        runNext();
    });
}

SafeTransfer *SafeTransfer::of(KJob *job)
{
    return job ? qobject_cast<SafeTransfer *>(job->property("wildosSafeTransfer").value<QObject *>()) : nullptr;
}

bool SafeTransfer::skipsLinkedFolder()
{
    if (!m_last || !linksToFolder(m_last->source)) {
        return false;
    }
    m_failed.remove(m_last->source);
    if (!m_linked.contains(m_last->source)) {
        m_linked.append(m_last->source);
    }
    return true;
}

bool SafeTransfer::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_job && event->type() == QEvent::ChildAdded) {
        if (auto fileJob = qobject_cast<KIO::FileCopyJob *>(static_cast<QChildEvent *>(event)->child())) {
            started(fileJob);
        }
    }
    return QObject::eventFilter(watched, event);
}

void SafeTransfer::started(KIO::FileCopyJob *fileJob)
{
    auto attempt = std::make_shared<Attempt>();
    attempt->source = fileJob->srcUrl();
    attempt->dest = fileJob->destUrl();
    attempt->size = KIO::filesize_t(fileJob->totalAmount(KJob::Bytes));
    m_sizes.insert(attempt->source, attempt->size);
    // Whether the name was free before this go decides whether a failed
    // copy may be taken away again: a file that was there stays.
    if (attempt->dest.isLocalFile()) {
        const QString path = attempt->dest.toLocalFile();
        attempt->existed = QFileInfo::exists(path) || QFileInfo(path).isSymLink() ? 1 : 0;
        attempt->partExisted = QFileInfo::exists(path + QStringLiteral(".part"));
    } else {
        // Asked alongside the copy. Should the copy get there first, the
        // name looks taken and nothing is taken away, never the reverse.
        auto stat = KIO::stat(attempt->dest, KIO::StatJob::DestinationSide, KIO::StatBasic, KIO::HideProgressInfo);
        connect(stat, &KJob::result, this, [stat, attempt] {
            attempt->existed = stat->error() == KIO::ERR_DOES_NOT_EXIST ? 0 : 1;
            if (attempt->whenKnown) {
                const auto then = std::move(attempt->whenKnown);
                attempt->whenKnown = nullptr;
                then();
            }
        });
    }
    m_active = attempt;
    m_last = attempt;
    connect(fileJob, &KJob::result, this, [this, attempt](KJob *job) {
        ended(attempt, job->error());
    });
}

void SafeTransfer::ended(const std::shared_ptr<Attempt> &attempt, int error)
{
    attempt->ended = true;
    if (m_active == attempt) {
        m_active.reset();
    }
    // A name clash is asked about and the file tried again; nothing was
    // written.
    if (!error || error == KIO::ERR_FILE_ALREADY_EXIST || error == KIO::ERR_DIR_ALREADY_EXIST || error == KIO::ERR_IDENTICAL_FILES) {
        return;
    }
    if (error == KIO::ERR_IS_DIRECTORY && linksToFolder(attempt->source)) {
        if (!m_linked.contains(attempt->source)) {
            m_linked.append(attempt->source);
        }
        return;
    }
    m_failed.insert(attempt->source);
    // Tidied straight away, while the question about the failure is still
    // open, so a Retry cannot be caught by it.
    ++m_tidying;
    tidyUp(attempt, [this] {
        --m_tidying;
        runNext();
    });
}

void SafeTransfer::tidyUp(const std::shared_ptr<Attempt> &attempt, const std::function<void()> &done)
{
    if (attempt->existed < 0) {
        attempt->whenKnown = [this, attempt, done] {
            tidyUp(attempt, done);
        };
        return;
    }
    QUrl part = attempt->dest;
    part.setPath(part.path() + QStringLiteral(".part"));
    auto removePart = [this, attempt, part, done] {
        if (attempt->partExisted) {
            done();
            return;
        }
        removeFile(part, this, done);
    };
    if (attempt->existed) {
        removePart();
        return;
    }
    removeFile(attempt->dest, this, removePart);
}

void SafeTransfer::copied(const QUrl &from, const QUrl &to, bool directory)
{
    m_failed.remove(from);
    if (!m_move) {
        return;
    }
    if (directory) {
        m_dirs.append(from);
        return;
    }
    const KIO::filesize_t size = m_sizes.value(from);
    enqueue([this, from, to, size](const std::function<void()> &done) {
        moveOn(from, to, size, done);
    });
}

void SafeTransfer::moveOn(const QUrl &from, const QUrl &to, KIO::filesize_t size, const std::function<void()> &done)
{
    look(to, this, [this, from, size, done](const Look &copy) {
        look(from, this, [this, from, size, done, copy](const Look &original) {
            const bool sameFile = copy.inode && copy.device == original.device && copy.inode == original.inode;
            // The copy must be all there: as big as the source is now and
            // as it was before the copy began (0 when that is not known).
            const bool whole = copy.there && copy.file && original.there && original.file && copy.size == original.size
                && (size == 0 || KIO::filesize_t(copy.size) == size) && !sameFile;
            if (!whole) {
                m_kept.append(from);
                done();
                return;
            }
            auto job = KIO::file_delete(from, KIO::HideProgressInfo);
            connect(job, &KJob::result, this, [this, job, from, done] {
                if (job->error()) {
                    m_kept.append(from);
                }
                done();
            });
        });
    });
}

void SafeTransfer::enqueue(const Task &task)
{
    m_tasks.append(task);
    runNext();
}

void SafeTransfer::runNext()
{
    if (m_busy || m_finished) {
        return;
    }
    if (m_tasks.isEmpty()) {
        if (m_copyEnded && m_tidying == 0) {
            finish();
        }
        return;
    }
    m_busy = true;
    const Task task = m_tasks.takeFirst();
    task([this] {
        m_busy = false;
        // Queued, so a long run of local files does not nest calls.
        QMetaObject::invokeMethod(this, &SafeTransfer::runNext, Qt::QueuedConnection);
    });
}

void SafeTransfer::finish()
{
    m_finished = true;
    removeDirs([this] {
        QList<QUrl> kept = m_kept;
        for (const QUrl &url : std::as_const(m_failed)) {
            if (!kept.contains(url)) {
                kept.append(url);
            }
        }
        Q_EMIT settled(kept, m_linked, m_cancelled);
        deleteLater();
    });
}

void SafeTransfer::removeDirs(const std::function<void()> &done)
{
    if (!m_move || m_dirs.isEmpty()) {
        done();
        return;
    }
    // Deepest first. Only an empty folder can be removed, so one that
    // still holds a file that did not move stays, and so does every
    // folder above it.
    std::stable_sort(m_dirs.begin(), m_dirs.end(), [](const QUrl &a, const QUrl &b) {
        return depth(a) > depth(b);
    });
    const QUrl dir = m_dirs.takeFirst();
    if (dir.isLocalFile()) {
        QDir().rmdir(dir.toLocalFile());
        removeDirs(done);
        return;
    }
    auto job = KIO::rmdir(dir);
    connect(job, &KJob::result, this, [this, done] {
        removeDirs(done);
    });
}

bool SafeTransfer::movesByRenaming(const QUrl &source, const QUrl &folder)
{
    if (source.isLocalFile() && folder.isLocalFile()) {
        struct stat from;
        struct stat to;
        return ::lstat(QFile::encodeName(source.toLocalFile()).constData(), &from) == 0
            && ::stat(QFile::encodeName(folder.toLocalFile()).constData(), &to) == 0 && from.st_dev == to.st_dev;
    }
    // Putting back from the Recycle Bin, which is on this PC.
    if (source.scheme() == QLatin1String("trash")) {
        return folder.isLocalFile();
    }
    if (source.isLocalFile() || folder.isLocalFile() || !sameAddress(source, folder) || source.password() != folder.password()) {
        return false;
    }
    // A rename cannot leave its share: between two shares each file has to
    // be copied, and the share worker fails those renames file by file.
    if (source.scheme() == QLatin1String("smb")) {
        return shareOf(source).compare(shareOf(folder), Qt::CaseInsensitive) == 0;
    }
    return true;
}

bool SafeTransfer::staysOnShare(const QList<QUrl> &sources, const QUrl &folder)
{
    return !sources.isEmpty() && !folder.host().isEmpty() && std::all_of(sources.cbegin(), sources.cend(), [&folder](const QUrl &source) {
        return movesByRenaming(source, folder);
    });
}

QUrl SafeTransfer::otherAddress(const QList<QUrl> &sources, const QUrl &folder)
{
    if (folder.isLocalFile()) {
        return QUrl();
    }
    for (const QUrl &source : sources) {
        const QUrl parent = source.adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash);
        if (!source.isLocalFile() && parent.scheme() == folder.scheme() && !sameAddress(parent, folder) && samePath(parent, folder)) {
            return parent;
        }
    }
    return QUrl();
}

void SafeTransfer::samePlace(const QUrl &folder, const QUrl &other, QObject *context, const std::function<void(bool)> &done)
{
    const QString name = QStringLiteral(".wildos-same-place-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QUrl marker = childUrl(folder, name);
    auto put = KIO::storedPut(QByteArray(), marker, -1, KIO::HideProgressInfo);
    QObject::connect(put, &KJob::result, context, [put, other, name, marker, context, done] {
        // A folder that cannot be written to cannot be copied into either.
        if (put->error()) {
            done(false);
            return;
        }
        auto stat = KIO::stat(childUrl(other, name), KIO::StatJob::SourceSide, KIO::StatBasic, KIO::HideProgressInfo);
        QObject::connect(stat, &KJob::result, context, [stat, marker, context, done] {
            const bool same = !stat->error();
            auto remove = KIO::file_delete(marker, KIO::HideProgressInfo);
            QObject::connect(remove, &KJob::result, context, [same, done] {
                done(same);
            });
        });
    });
}
