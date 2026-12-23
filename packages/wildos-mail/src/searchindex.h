#pragma once

#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <camel/camel.h>

class MailEngine;
struct sqlite3;

// The words a person reads in a message: its plain text, or its HTML with
// the tags taken out. Attachments are left alone.
QString readableText(CamelMimeMessage *message);
// A line of the message around the words found, as the list shows it.
QString snippetAround(const QString &text, qsizetype at, qsizetype length);

// A full-text index (SQLite FTS5) of the mail kept on this PC, in Mail's
// cache folder, so searching message text answers at once instead of
// reading every message again. It fills on its own low-priority thread as
// messages are opened or downloaded to keep, and catches up with what was
// kept before it existed. A message Gmail files under several labels is
// read and stored once.
class SearchIndex
{
public:
    static SearchIndex &instance();

    // A message whose text is now on this PC (opened, say). It is read
    // again from the copy on disk on the index's thread, never from the
    // caller's object, which another thread may still be using.
    void noteCached(CamelFolder *folder, const QString &accountId, const QString &fullName, const QString &uid);
    // Camel's word on a folder: what left it leaves the index, and what
    // came in is looked for once it has had time to download.
    void folderChanged(MailEngine *engine, const QString &accountId, const QString &fullName, const QStringList &added,
                       const QStringList &removed);
    void forgetAccount(const QString &accountId);
    // Indexes, a folder at a time and a little at a time, every message
    // kept on this PC that isn't in the index yet. Calls close together
    // make one pass.
    void backfill(MailEngine *engine, int delayMs = 20000);

    struct Hit {
        QString uid;
        // Camel's hash of the Message-ID the text was stored with, 0 when
        // the message had none. A folder whose UIDs were reused no longer
        // matches it.
        quint64 messageId = 0;
        qint64 textId = 0;
    };
    // The messages of a folder whose text has every word typed, each as the
    // start of a word, in any order. Called on a worker thread.
    QList<Hit> match(const QString &accountId, const QString &fullName, const QByteArray &ftsQuery);
    QString text(qint64 textId);
    // Whether any message but this one (Camel's hash of its Message-ID) is
    // from the address.
    bool hasOtherFrom(const QString &address, quint64 messageId);
    // The UIDs of a folder the index holds.
    QSet<QString> indexed(const QString &accountId, const QString &fullName);
    // Reads and stores one message now, on the caller's thread, and returns
    // its text; empty when it isn't kept on this PC.
    QString indexNow(CamelFolder *folder, const QString &accountId, const QString &fullName, const QString &uid);
    // The best matches anywhere, for search suggestions, with every place
    // each is filed: folders[i] holds uids[i].
    struct Top {
        QString accountId;
        QStringList folders;
        QStringList uids;
        QString subject;
        QString sender;
        qint64 date = 0;
    };
    QList<Top> top(const QString &typed, int limit);
    // The FTS5 query for what was typed: every word as a prefix. Empty when
    // nothing searchable was typed.
    static QByteArray ftsQuery(const QString &typed);
    // True when the copy of the message is on this PC, without reading it.
    static bool isCached(CamelFolder *folder, const QString &uid);

private:
    SearchIndex();
    bool open();
    qint64 textFor(const QString &accountId, quint64 messageId);
    void place(const QString &accountId, const QString &fullName, const QString &uid, qint64 textId);
    void drop(const QString &accountId, const QString &fullName, const QStringList &uids);
    void runBackfill(const QList<QPair<QString, QString>> &folders, bool prune);
    void indexFolder(CamelFolder *folder, const QString &accountId, const QString &fullName, bool prune);

    QMutex m_lock;
    sqlite3 *m_db = nullptr;
    bool m_broken = false;
    QThreadPool m_pool;
    QTimer m_backfillTimer;
    MailEngine *m_engine = nullptr;
    // A pass over every folder is due, rather than only those that gained
    // messages.
    bool m_fullPass = false;
    QSet<QPair<QString, QString>> m_dirty;
};
