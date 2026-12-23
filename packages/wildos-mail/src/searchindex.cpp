#include "searchindex.h"

#include "mailengine.h"

#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QThread>

#include <sqlite3.h>

#include <algorithm>

namespace
{
const QChar keySep = QLatin1Char('\x1f');
// Bumped when the tables change; an older index is thrown away and built
// again.
constexpr int schemaVersion = 1;
// Past this a message's text is long enough to be found by; a huge one
// would only swell the index.
constexpr qsizetype maxText = 200000;

QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QByteArray decodedBytes(CamelDataWrapper *wrapper)
{
    GByteArray *bytes = g_byte_array_new();
    CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
    camel_data_wrapper_decode_to_stream_sync(wrapper, stream, nullptr, nullptr);
    QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
    g_object_unref(stream);
    return out;
}

QString partText(CamelMimePart *part)
{
    const QByteArray bytes = decodedBytes(camel_medium_get_content(CAMEL_MEDIUM(part)));
    const char *charset = camel_content_type_param(camel_mime_part_get_content_type(part), "charset");
    QStringDecoder decoder(charset && *charset ? charset : "UTF-8");
    if (!decoder.isValid()) {
        decoder = QStringDecoder(QStringDecoder::Utf8);
    }
    return decoder(bytes);
}

void collectText(CamelMimePart *part, QString &plain, QString &html)
{
    CamelDataWrapper *content = camel_medium_get_content(CAMEL_MEDIUM(part));
    if (!content) {
        return;
    }
    if (CAMEL_IS_MULTIPART(content)) {
        CamelMultipart *multi = CAMEL_MULTIPART(content);
        for (guint i = 0; i < camel_multipart_get_number(multi); ++i) {
            collectText(camel_multipart_get_part(multi, i), plain, html);
        }
        return;
    }
    const char *disposition = camel_mime_part_get_disposition(part);
    if (disposition && g_ascii_strcasecmp(disposition, "attachment") == 0) {
        return;
    }
    CamelContentType *type = camel_mime_part_get_content_type(part);
    if (camel_content_type_is(type, "text", "plain")) {
        plain += partText(part) + QLatin1Char('\n');
    } else if (camel_content_type_is(type, "text", "html")) {
        html += partText(part) + QLatin1Char('\n');
    }
}

// A statement that finalises itself, so an early return never leaks one.
class Statement
{
public:
    Statement(sqlite3 *db, const char *sql)
    {
        if (db && sqlite3_prepare_v2(db, sql, -1, &m_stmt, nullptr) != SQLITE_OK) {
            qWarning() << "search index:" << sqlite3_errmsg(db);
            m_stmt = nullptr;
        }
    }
    ~Statement()
    {
        sqlite3_finalize(m_stmt);
    }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    explicit operator bool() const
    {
        return m_stmt;
    }
    Statement &bind(int i, const QString &text)
    {
        const QByteArray utf8 = text.toUtf8();
        sqlite3_bind_text(m_stmt, i, utf8.constData(), int(utf8.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Statement &bind(int i, const QByteArray &text)
    {
        sqlite3_bind_text(m_stmt, i, text.constData(), int(text.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Statement &bind(int i, qint64 value)
    {
        sqlite3_bind_int64(m_stmt, i, value);
        return *this;
    }
    // Camel's Message-ID hash as SQLite's signed integer; none is NULL, so
    // messages without one never share a text.
    Statement &bindId(int i, quint64 messageId)
    {
        if (messageId == 0) {
            sqlite3_bind_null(m_stmt, i);
        } else {
            sqlite3_bind_int64(m_stmt, i, qint64(messageId));
        }
        return *this;
    }
    bool step()
    {
        return m_stmt && sqlite3_step(m_stmt) == SQLITE_ROW;
    }
    bool run()
    {
        if (!m_stmt) {
            return false;
        }
        const int rc = sqlite3_step(m_stmt);
        sqlite3_reset(m_stmt);
        return rc == SQLITE_DONE || rc == SQLITE_ROW;
    }
    void reset()
    {
        sqlite3_reset(m_stmt);
        sqlite3_clear_bindings(m_stmt);
    }
    qint64 integer(int column) const
    {
        return sqlite3_column_int64(m_stmt, column);
    }
    QString text(int column) const
    {
        return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(m_stmt, column)), sqlite3_column_bytes(m_stmt, column));
    }

private:
    sqlite3_stmt *m_stmt = nullptr;
};

void exec(sqlite3 *db, const char *sql)
{
    char *message = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &message) != SQLITE_OK) {
        qWarning() << "search index:" << message;
    }
    sqlite3_free(message);
}
}

QString readableText(CamelMimeMessage *message)
{
    QString plain;
    QString html;
    collectText(CAMEL_MIME_PART(message), plain, html);
    if (!plain.trimmed().isEmpty()) {
        return plain.simplified();
    }
    static const QRegularExpression hidden(QStringLiteral("<(style|script|head)[^>]*>.*?</\\1>"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    html.remove(hidden);
    html.replace(tags, QStringLiteral(" "));
    html.replace(QLatin1String("&nbsp;"), QLatin1String(" ")).replace(QLatin1String("&amp;"), QLatin1String("&"));
    html.replace(QLatin1String("&lt;"), QLatin1String("<")).replace(QLatin1String("&gt;"), QLatin1String(">"));
    html.replace(QLatin1String("&quot;"), QLatin1String("\"")).replace(QLatin1String("&#39;"), QLatin1String("'"));
    return html.simplified();
}

QString snippetAround(const QString &text, qsizetype at, qsizetype length)
{
    // About as much as one line of the list holds at its usual width.
    qsizetype start = qMax<qsizetype>(0, at - 30);
    qsizetype end = qMin<qsizetype>(text.size(), at + length + 50);
    while (end < text.size() && end > at + length && !text.at(end).isSpace()) {
        --end;
    }
    while (start > 0 && start < at && !text.at(start - 1).isSpace()) {
        ++start;
    }
    QString out = text.mid(start, end - start).trimmed();
    if (start > 0) {
        out.prepend(QChar(0x2026));
    }
    if (end < text.size()) {
        out.append(QChar(0x2026));
    }
    return out;
}

SearchIndex &SearchIndex::instance()
{
    // Never destroyed: its thread may still be writing as Mail quits, and
    // SQLite's journal makes an interrupted write harmless.
    static SearchIndex *index = new SearchIndex();
    return *index;
}

SearchIndex::SearchIndex()
{
    // One writer keeps SQLite's lock simple; at the lowest priority it only
    // gets the processor when nothing else wants it.
    m_pool.setMaxThreadCount(1);
    m_pool.setThreadPriority(QThread::LowestPriority);
    m_backfillTimer.setSingleShot(true);
    if (QCoreApplication *app = QCoreApplication::instance()) {
        m_backfillTimer.moveToThread(app->thread());
    }
    QObject::connect(&m_backfillTimer, &QTimer::timeout, &m_backfillTimer, [this]() {
        if (!m_engine) {
            return;
        }
        QList<QPair<QString, QString>> folders;
        const bool full = std::exchange(m_fullPass, false);
        if (full) {
            for (const QVariant &v : m_engine->searchFolderChoices()) {
                const QString key = v.toMap().value(QStringLiteral("key")).toString();
                const qsizetype sep = key.indexOf(keySep);
                if (sep > 0) {
                    folders.append({key.left(sep), key.mid(sep + 1)});
                }
            }
            m_dirty.clear();
        } else {
            folders = QList<QPair<QString, QString>>(m_dirty.cbegin(), m_dirty.cend());
            m_dirty.clear();
        }
        if (folders.isEmpty()) {
            return;
        }
        m_pool.start([this, folders, full]() {
            runBackfill(folders, full);
        });
    });
}

bool SearchIndex::open()
{
    if (m_db || m_broken) {
        return m_db;
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QByteArray path = (dir + QStringLiteral("/search-index.db")).toUtf8();
    if (sqlite3_open_v2(path.constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        qWarning() << "search index: couldn't open" << path << sqlite3_errmsg(m_db);
        sqlite3_close(m_db);
        m_db = nullptr;
        m_broken = true;
        return false;
    }
    // Mail's window and its background copy may both have it open.
    sqlite3_busy_timeout(m_db, 3000);
    exec(m_db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    int version = 0;
    {
        Statement q(m_db, "PRAGMA user_version");
        if (q.step()) {
            version = int(q.integer(0));
        }
    }
    if (version != schemaVersion) {
        exec(m_db, "DROP TABLE IF EXISTS docs; DROP TABLE IF EXISTS texts; DROP TABLE IF EXISTS fts;");
    }
    // texts: one per message, however many folders file it. docs: where
    // each is filed. fts: the words, with the same rowid as texts. Two- and
    // three-letter prefixes are indexed so suggestions stay quick from the
    // first letters typed.
    exec(m_db,
         "CREATE TABLE IF NOT EXISTS texts(tid INTEGER PRIMARY KEY, account TEXT NOT NULL, mid INTEGER, subject TEXT, sender TEXT,"
         " date INTEGER, UNIQUE(account, mid));"
         "CREATE TABLE IF NOT EXISTS docs(account TEXT NOT NULL, folder TEXT NOT NULL, uid TEXT NOT NULL, tid INTEGER NOT NULL,"
         " PRIMARY KEY(account, folder, uid)) WITHOUT ROWID;"
         "CREATE INDEX IF NOT EXISTS docs_tid ON docs(tid);"
         "CREATE VIRTUAL TABLE IF NOT EXISTS fts USING fts5(subject, sender, body, tokenize='unicode61 remove_diacritics 2', prefix='2 3');");
    exec(m_db, QByteArray("PRAGMA user_version=" + QByteArray::number(schemaVersion)).constData());
    return true;
}

QByteArray SearchIndex::ftsQuery(const QString &typed)
{
    QByteArrayList terms;
    for (QString word : typed.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        word.remove(QLatin1Char('"'));
        if (!std::any_of(word.cbegin(), word.cend(), [](QChar c) {
                return c.isLetterOrNumber();
            })) {
            continue;
        }
        terms << "\"" + word.toUtf8() + "\"*";
    }
    return terms.join(' ');
}

bool SearchIndex::isCached(CamelFolder *folder, const QString &uid)
{
    gchar *path = camel_folder_get_filename(folder, uid.toUtf8().constData(), nullptr);
    if (!path) {
        // The store doesn't say where it keeps messages; reading it will.
        return true;
    }
    const bool there = g_file_test(path, G_FILE_TEST_IS_REGULAR);
    g_free(path);
    return there;
}

qint64 SearchIndex::textFor(const QString &accountId, quint64 messageId)
{
    if (messageId == 0) {
        return 0;
    }
    Statement q(m_db, "SELECT tid FROM texts WHERE account = ?1 AND mid = ?2");
    q.bind(1, accountId).bindId(2, messageId);
    return q.step() ? q.integer(0) : 0;
}

void SearchIndex::place(const QString &accountId, const QString &fullName, const QString &uid, qint64 textId)
{
    Statement q(m_db, "INSERT OR REPLACE INTO docs(account, folder, uid, tid) VALUES(?1, ?2, ?3, ?4)");
    q.bind(1, accountId).bind(2, fullName).bind(3, uid).bind(4, textId);
    q.run();
}

QString SearchIndex::indexNow(CamelFolder *folder, const QString &accountId, const QString &fullName, const QString &uid)
{
    const QByteArray u = uid.toUtf8();
    CamelMessageInfo *mi = camel_folder_get_message_info(folder, u.constData());
    if (!mi) {
        return {};
    }
    const quint64 messageId = camel_message_info_get_message_id(mi);
    const QString subject = str(camel_message_info_get_subject(mi));
    const QString sender = str(camel_message_info_get_from(mi));
    const qint64 date = qint64(camel_message_info_get_date_sent(mi));
    g_object_unref(mi);
    {
        QMutexLocker lock(&m_lock);
        if (!open()) {
            return {};
        }
        if (const qint64 tid = textFor(accountId, messageId)) {
            place(accountId, fullName, uid, tid);
            Statement q(m_db, "SELECT body FROM fts WHERE rowid = ?1");
            q.bind(1, tid);
            return q.step() ? q.text(0) : QString();
        }
    }
    if (!isCached(folder, uid)) {
        return {};
    }
    CamelMimeMessage *message = camel_folder_get_message_cached(folder, u.constData(), nullptr);
    if (!message) {
        return {};
    }
    const QString text = readableText(message).left(maxText);
    g_object_unref(message);

    QMutexLocker lock(&m_lock);
    exec(m_db, "BEGIN");
    // Another thread may have stored the same message meanwhile.
    qint64 tid = textFor(accountId, messageId);
    if (!tid) {
        Statement t(m_db, "INSERT INTO texts(account, mid, subject, sender, date) VALUES(?1, ?2, ?3, ?4, ?5)");
        t.bind(1, accountId).bindId(2, messageId).bind(3, subject).bind(4, sender).bind(5, date);
        if (t.run()) {
            tid = sqlite3_last_insert_rowid(m_db);
            Statement f(m_db, "INSERT INTO fts(rowid, subject, sender, body) VALUES(?1, ?2, ?3, ?4)");
            f.bind(1, tid).bind(2, subject).bind(3, sender).bind(4, text);
            f.run();
        }
    }
    if (tid) {
        place(accountId, fullName, uid, tid);
    }
    exec(m_db, "COMMIT");
    return text;
}

void SearchIndex::drop(const QString &accountId, const QString &fullName, const QStringList &uids)
{
    if (uids.isEmpty() || !open()) {
        return;
    }
    exec(m_db, "BEGIN");
    Statement find(m_db, "SELECT tid FROM docs WHERE account = ?1 AND folder = ?2 AND uid = ?3");
    Statement remove(m_db, "DELETE FROM docs WHERE account = ?1 AND folder = ?2 AND uid = ?3");
    Statement others(m_db, "SELECT 1 FROM docs WHERE tid = ?1 LIMIT 1");
    Statement text(m_db, "DELETE FROM texts WHERE tid = ?1");
    Statement words(m_db, "DELETE FROM fts WHERE rowid = ?1");
    for (const QString &uid : uids) {
        find.reset();
        find.bind(1, accountId).bind(2, fullName).bind(3, uid);
        if (!find.step()) {
            continue;
        }
        const qint64 tid = find.integer(0);
        remove.reset();
        remove.bind(1, accountId).bind(2, fullName).bind(3, uid);
        remove.run();
        // A Gmail message still filed under another label keeps its text.
        others.reset();
        others.bind(1, tid);
        if (others.step()) {
            continue;
        }
        text.reset();
        text.bind(1, tid);
        text.run();
        words.reset();
        words.bind(1, tid);
        words.run();
    }
    exec(m_db, "COMMIT");
}

void SearchIndex::noteCached(CamelFolder *folder, const QString &accountId, const QString &fullName, const QString &uid)
{
    if (!folder) {
        return;
    }
    g_object_ref(folder);
    m_pool.start([this, folder, accountId, fullName, uid]() {
        bool known = false;
        {
            QMutexLocker lock(&m_lock);
            if (open()) {
                Statement q(m_db, "SELECT 1 FROM docs WHERE account = ?1 AND folder = ?2 AND uid = ?3");
                q.bind(1, accountId).bind(2, fullName).bind(3, uid);
                known = q.step();
            }
        }
        if (!known) {
            indexNow(folder, accountId, fullName, uid);
        }
        g_object_unref(folder);
    });
}

void SearchIndex::folderChanged(MailEngine *engine, const QString &accountId, const QString &fullName, const QStringList &added,
                                const QStringList &removed)
{
    m_engine = engine;
    if (!removed.isEmpty()) {
        m_pool.start([this, accountId, fullName, removed]() {
            QMutexLocker lock(&m_lock);
            drop(accountId, fullName, removed);
        });
    }
    if (!added.isEmpty()) {
        m_dirty.insert({accountId, fullName});
        if (!m_backfillTimer.isActive()) {
            // Long enough for a message being downloaded to keep to land.
            m_backfillTimer.start(15000);
        }
    }
}

void SearchIndex::forgetAccount(const QString &accountId)
{
    m_pool.start([this, accountId]() {
        QMutexLocker lock(&m_lock);
        if (!open()) {
            return;
        }
        Statement docs(m_db, "DELETE FROM docs WHERE account = ?1");
        docs.bind(1, accountId);
        docs.run();
        Statement words(m_db, "DELETE FROM fts WHERE rowid IN (SELECT tid FROM texts WHERE account = ?1)");
        words.bind(1, accountId);
        words.run();
        Statement texts(m_db, "DELETE FROM texts WHERE account = ?1");
        texts.bind(1, accountId);
        texts.run();
    });
}

void SearchIndex::backfill(MailEngine *engine, int delayMs)
{
    m_engine = engine;
    m_fullPass = true;
    if (!m_backfillTimer.isActive() || m_backfillTimer.remainingTime() > delayMs) {
        m_backfillTimer.start(delayMs);
    }
}

void SearchIndex::runBackfill(const QList<QPair<QString, QString>> &folders, bool prune)
{
    MailEngine *engine = m_engine;
    if (!engine) {
        return;
    }
    for (const auto &[accountId, fullName] : folders) {
        CamelFolder *folder = engine->folderSync(accountId, fullName, nullptr);
        if (folder) {
            indexFolder(folder, accountId, fullName, prune);
        }
    }
}

void SearchIndex::indexFolder(CamelFolder *folder, const QString &accountId, const QString &fullName, bool prune)
{
    const QSet<QString> have = indexed(accountId, fullName);
    QSet<QString> present;
    GPtrArray *uids = camel_folder_get_uids(folder);
    if (!uids) {
        return;
    }
    // IMAP numbers messages as they arrive, so from the end is newest
    // first: what is searched for most is ready soonest.
    for (guint i = uids->len; i > 0; --i) {
        const QString uid = str(static_cast<const char *>(uids->pdata[i - 1]));
        present.insert(uid);
        if (have.contains(uid)) {
            continue;
        }
        // Skipped without reading anything when the message isn't kept on
        // this PC, which is most of a large mailbox.
        if (!isCached(folder, uid)) {
            continue;
        }
        indexNow(folder, accountId, fullName, uid);
        // Leaves the disk to the mail list and the reading pane.
        QThread::msleep(2);
    }
    camel_folder_free_uids(folder, uids);
    if (prune) {
        QStringList gone;
        for (const QString &uid : have) {
            if (!present.contains(uid)) {
                gone.append(uid);
            }
        }
        QMutexLocker lock(&m_lock);
        drop(accountId, fullName, gone);
    }
}

QSet<QString> SearchIndex::indexed(const QString &accountId, const QString &fullName)
{
    QSet<QString> out;
    QMutexLocker lock(&m_lock);
    if (!open()) {
        return out;
    }
    Statement q(m_db, "SELECT uid FROM docs WHERE account = ?1 AND folder = ?2");
    q.bind(1, accountId).bind(2, fullName);
    while (q.step()) {
        out.insert(q.text(0));
    }
    return out;
}

QList<SearchIndex::Hit> SearchIndex::match(const QString &accountId, const QString &fullName, const QByteArray &ftsQuery)
{
    QList<Hit> out;
    if (ftsQuery.isEmpty()) {
        return out;
    }
    QMutexLocker lock(&m_lock);
    if (!open()) {
        return out;
    }
    Statement q(m_db,
                "SELECT d.uid, t.mid, d.tid FROM docs d JOIN texts t ON t.tid = d.tid"
                " WHERE d.account = ?1 AND d.folder = ?2 AND d.tid IN (SELECT rowid FROM fts WHERE fts MATCH ?3)");
    q.bind(1, accountId).bind(2, fullName).bind(3, ftsQuery);
    while (q.step()) {
        out.append({q.text(0), quint64(q.integer(1)), q.integer(2)});
    }
    return out;
}

QString SearchIndex::text(qint64 textId)
{
    QMutexLocker lock(&m_lock);
    if (!open()) {
        return {};
    }
    Statement q(m_db, "SELECT body FROM fts WHERE rowid = ?1");
    q.bind(1, textId);
    return q.step() ? q.text(0) : QString();
}

bool SearchIndex::hasOtherFrom(const QString &address, quint64 messageId)
{
    QMutexLocker lock(&m_lock);
    if (!open()) {
        return false;
    }
    // The words of the address in a row, which finds bob.ann@good.test for
    // ann@good.test too, so what is found is looked at again.
    Statement q(m_db, "SELECT t.mid, t.sender FROM fts JOIN texts t ON t.tid = fts.rowid WHERE fts MATCH ?1");
    q.bind(1, "sender : \"" + QString(address).remove(QLatin1Char('"')).toUtf8() + "\"");
    while (q.step()) {
        const QString sender = q.text(1);
        if (quint64(q.integer(0)) != messageId
            && (sender.compare(address, Qt::CaseInsensitive) == 0 || sender.contains(QLatin1Char('<') + address + QLatin1Char('>'), Qt::CaseInsensitive))) {
            return true;
        }
    }
    return false;
}

QList<SearchIndex::Top> SearchIndex::top(const QString &typed, int limit)
{
    QList<Top> out;
    const QByteArray query = ftsQuery(typed);
    if (query.isEmpty() || limit <= 0) {
        return out;
    }
    QMutexLocker lock(&m_lock);
    if (!open()) {
        return out;
    }
    // The most relevant few, subject words counting most, then the newest
    // of those first, as Outlook's top results lean to recent mail.
    Statement q(m_db,
                "SELECT t.tid, t.account, t.subject, t.sender, t.date FROM fts JOIN texts t ON t.tid = fts.rowid"
                " WHERE fts MATCH ?1 ORDER BY bm25(fts, 8.0, 4.0, 1.0) LIMIT ?2");
    q.bind(1, query).bind(2, qint64(limit) * 4);
    QList<QPair<qint64, Top>> found;
    while (q.step()) {
        Top t;
        t.accountId = q.text(1);
        t.subject = q.text(2);
        t.sender = q.text(3);
        t.date = q.integer(4);
        found.append({q.integer(0), t});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return a.second.date > b.second.date;
    });
    Statement places(m_db, "SELECT folder, uid FROM docs WHERE tid = ?1");
    for (auto &[tid, t] : found) {
        places.reset();
        places.bind(1, tid);
        while (places.step()) {
            t.folders.append(places.text(0));
            t.uids.append(places.text(1));
        }
        if (!t.uids.isEmpty()) {
            out.append(t);
        }
    }
    return out;
}
