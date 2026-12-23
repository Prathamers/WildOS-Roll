#include "muted.h"

#include "accounts.h"
#include "mailengine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace
{
const QChar keySep = QLatin1Char('\x1f');

// Half a year without a message and a conversation is over.
constexpr int keepDays = 183;
// How far the server's clock may be behind this PC's before a message that
// came after muting looks older than it.
constexpr int clockSlack = 10 * 60;

QString mutedPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/muted.json");
}

// As text: JSON's numbers can't hold 64 bits.
QJsonArray toJson(const QSet<quint64> &ids)
{
    QList<quint64> sorted(ids.cbegin(), ids.cend());
    std::sort(sorted.begin(), sorted.end());
    QJsonArray out;
    for (quint64 id : std::as_const(sorted)) {
        out.append(QString::number(id, 16));
    }
    return out;
}

QSet<quint64> fromJson(const QJsonValue &value)
{
    QSet<quint64> out;
    for (const QJsonValue &v : value.toArray()) {
        bool ok = false;
        const quint64 id = v.toString().toULongLong(&ok, 16);
        if (ok && id != 0) {
            out.insert(id);
        }
    }
    return out;
}

// What a message is remembered by. One without a Message-ID has only its
// place in the folder.
quint64 seenId(const MessageRow &r)
{
    return r.messageId != 0 ? r.messageId : quint64(qHash(r.key(), 0)) | 1;
}

QList<quint64> referencesOf(const CamelMessageInfo *info)
{
    QList<quint64> out;
    if (const GArray *refs = camel_message_info_get_references(info)) {
        for (guint i = 0; i < refs->len; ++i) {
            out.append(g_array_index(refs, guint64, i));
        }
    }
    return out;
}
}

bool MutedConversation::has(quint64 messageId, const QList<quint64> &references) const
{
    return (messageId != 0 && ids.contains(messageId)) || std::any_of(references.cbegin(), references.cend(), [this](quint64 r) {
               return r != 0 && ids.contains(r);
           });
}

void MutedConversations::load()
{
    QFile file(mutedPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = v.toObject();
        MutedConversation c;
        c.id = o.value(QStringLiteral("id")).toString();
        c.accountId = o.value(QStringLiteral("accountId")).toString();
        c.subject = o.value(QStringLiteral("subject")).toString();
        c.since = QDateTime::fromString(o.value(QStringLiteral("since")).toString(), Qt::ISODate);
        c.last = QDateTime::fromString(o.value(QStringLiteral("last")).toString(), Qt::ISODate);
        c.ids = fromJson(o.value(QStringLiteral("ids")));
        c.seen = fromJson(o.value(QStringLiteral("seen")));
        // Without its time, nothing could tell its new messages from old.
        if (!c.id.isEmpty() && c.since.isValid() && !c.ids.isEmpty()) {
            m_list.append(c);
        }
    }
    prune();
    reindex();
}

void MutedConversations::save()
{
    prune();
    reindex();
    QJsonArray list;
    for (const MutedConversation &c : std::as_const(m_list)) {
        list.append(QJsonObject{{QStringLiteral("id"), c.id},
                                {QStringLiteral("accountId"), c.accountId},
                                {QStringLiteral("subject"), c.subject},
                                {QStringLiteral("since"), c.since.toUTC().toString(Qt::ISODate)},
                                {QStringLiteral("last"), c.last.toUTC().toString(Qt::ISODate)},
                                {QStringLiteral("ids"), toJson(c.ids)},
                                {QStringLiteral("seen"), toJson(c.seen)}});
    }
    QDir().mkpath(QFileInfo(mutedPath()).absolutePath());
    QSaveFile file(mutedPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson());
        file.commit();
    }
}

void MutedConversations::prune()
{
    const QDateTime oldest = QDateTime::currentDateTime().addDays(-keepDays);
    m_list.removeIf([&oldest](const MutedConversation &c) {
        return std::max(c.since, c.last) < oldest;
    });
}

void MutedConversations::reindex()
{
    m_index.clear();
    for (int i = 0; i < m_list.size(); ++i) {
        QHash<quint64, int> &index = m_index[m_list.at(i).accountId];
        for (quint64 id : m_list.at(i).ids) {
            index.insert(id, i);
        }
    }
}

const MutedConversation *MutedConversations::find(const QString &accountId, quint64 messageId, const QList<quint64> &references) const
{
    const auto account = m_index.constFind(accountId);
    if (account == m_index.cend()) {
        return nullptr;
    }
    if (const auto it = account->constFind(messageId); messageId != 0 && it != account->cend()) {
        return &m_list.at(*it);
    }
    for (quint64 r : references) {
        if (const auto it = account->constFind(r); r != 0 && it != account->cend()) {
            return &m_list.at(*it);
        }
    }
    return nullptr;
}

MutedConversation *MutedConversations::byId(const QString &id)
{
    for (MutedConversation &c : m_list) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

void MutedConversations::add(MutedConversation conversation)
{
    m_list.removeIf([&conversation](const MutedConversation &c) {
        if (c.accountId != conversation.accountId || !c.ids.intersects(conversation.ids)) {
            return false;
        }
        conversation.ids.unite(c.ids);
        conversation.seen.unite(c.seen);
        return true;
    });
    m_list.append(conversation);
    save();
}

bool MutedConversations::remove(const QString &id)
{
    const bool removed = m_list.removeIf([&id](const MutedConversation &c) {
        return c.id == id;
    }) > 0;
    if (removed) {
        save();
    }
    return removed;
}

bool MutedConversations::removeAccount(const QString &accountId)
{
    const bool removed = m_list.removeIf([&accountId](const MutedConversation &c) {
        return c.accountId == accountId;
    }) > 0;
    if (removed) {
        save();
    }
    return removed;
}

// Muting in the engine.

QVariantList MailEngine::mutedConversations() const
{
    QList<MutedConversation> list = m_muted.all();
    std::sort(list.begin(), list.end(), [](const MutedConversation &a, const MutedConversation &b) {
        return a.since > b.since;
    });
    QVariantList out;
    for (const MutedConversation &c : std::as_const(list)) {
        const Account *account = m_store.find(c.accountId);
        if (account) {
            out.append(QVariantMap{{QStringLiteral("id"), c.id},
                                   {QStringLiteral("subject"), c.subject.isEmpty() ? tr("(No subject)") : c.subject},
                                   {QStringLiteral("account"), account->email},
                                   {QStringLiteral("since"), c.since}});
        }
    }
    return out;
}

bool MailEngine::isMuted(const QString &key) const
{
    const MessageRow *r = m_messageModel->row(key);
    return r && m_muted.find(r->accountId, r->messageId, r->references);
}

bool MailEngine::canMute(const QString &key) const
{
    const MessageRow *r = m_messageModel->row(key);
    return r && r->folder != QLatin1String(".outbox") && (r->messageId != 0 || !r->references.isEmpty());
}

QSet<QString> MailEngine::ownAddresses() const
{
    QSet<QString> own;
    for (const Account &a : m_store.accounts()) {
        for (const QString &from : fromAddresses(a.id)) {
            const qsizetype open = from.indexOf(QLatin1Char('<'));
            own.insert((open >= 0 ? from.mid(open + 1).section(QLatin1Char('>'), 0, 0) : from).trimmed().toLower());
        }
    }
    return own;
}

void MailEngine::muteConversation(const QString &key)
{
    if (!canMute(key)) {
        return;
    }
    const MessageRow picked = *m_messageModel->row(key);
    MutedConversation c;
    c.id = AccountStore::newId();
    c.accountId = picked.accountId;
    c.subject = picked.subject;
    c.since = c.last = QDateTime::currentDateTime();
    const auto take = [&c](const MessageRow &r) {
        const qsizetype before = c.ids.size();
        if (r.messageId != 0) {
            c.ids.insert(r.messageId);
        }
        for (quint64 id : r.references) {
            if (id != 0) {
                c.ids.insert(id);
            }
        }
        return c.ids.size() != before;
    };
    take(picked);
    // Every message read so far that belongs with it, through as many
    // answers to answers as it takes.
    QList<const QList<MessageRow> *> known;
    for (auto it = m_folderRows.cbegin(); it != m_folderRows.cend(); ++it) {
        if (it.key().startsWith(c.accountId + keySep)) {
            known.append(&it.value());
        }
    }
    for (bool more = true; more;) {
        more = false;
        for (const QList<MessageRow> *rows : std::as_const(known)) {
            for (const MessageRow &r : *rows) {
                if (c.has(r.messageId, r.references) && take(r)) {
                    more = true;
                }
            }
        }
    }
    c.seen = c.ids;

    const QSet<QString> own = ownAddresses();
    QStringList inbox;
    for (const MessageRow &r : m_folderRows.value(c.accountId + keySep + roleFullName(c.accountId, QStringLiteral("inbox")))) {
        if (c.has(r.messageId, r.references)) {
            c.seen.insert(seenId(r));
            if (!own.contains(r.fromAddress.toLower()) && !m_pendingGone.contains(r.key())) {
                inbox.append(r.key());
            }
        }
    }
    m_muted.add(c);
    mutedMoved();
    m_muteToUndo = c.id;
    if (!inbox.isEmpty() && !roleFullName(c.accountId, QStringLiteral("archive")).isEmpty()) {
        transfer(inbox, QStringLiteral("archive"), {}, false);
    } else {
        offerUndo();
    }
    m_muteToUndo.clear();
}

void MailEngine::unmuteConversation(const QString &key)
{
    if (const MessageRow *r = m_messageModel->row(key)) {
        if (const MutedConversation *c = m_muted.find(r->accountId, r->messageId, r->references)) {
            unmute(QString(c->id));
        }
    }
}

void MailEngine::unmute(const QString &id)
{
    if (m_muted.remove(id)) {
        mutedMoved();
    }
}

void MailEngine::mutedMoved()
{
    m_messageModel->mutedMoved();
    Q_EMIT mutedChanged();
}

// From whichever account: it is the same person.
void MailEngine::personReplied(const QList<quint64> &references, const QDateTime &when)
{
    for (const Account &a : m_store.accounts()) {
        const MutedConversation *c = m_muted.find(a.id, 0, references);
        if (c && when.toSecsSinceEpoch() >= c->since.toSecsSinceEpoch()) {
            unmute(QString(c->id));
        }
    }
}

QSet<QString> MailEngine::holdMuted(const QString &accountId, const QList<MessageRow> &inboxRows)
{
    QSet<QString> held;
    if (!m_muted.holds(accountId)) {
        return held;
    }
    struct Work {
        MutedConversation conversation;
        QList<MessageRow> rows;
        QList<MessageRow> own;
        bool replied = false;
    };
    const QSet<QString> own = ownAddresses();
    const Live live = m_live.value(accountId);
    // Nothing is done before the server can be asked and the folders are
    // known; those messages wait, quietly, for the next look.
    const bool ready = live.connected && !live.folders.isEmpty();
    auto work = std::make_shared<QHash<QString, Work>>();
    for (const MessageRow &r : inboxRows) {
        const MutedConversation *c = m_muted.find(accountId, r.messageId, r.references);
        if (!c) {
            continue;
        }
        const QString key = r.key();
        if (m_mutedBusy.contains(key)) {
            held.insert(key);
            continue;
        }
        // By when the server got it: only what came after muting moves,
        // whatever this PC happens to be seeing for the first time.
        // The rest of the conversation stays put, but quiet.
        if (c->seen.contains(seenId(r)) || r.date < c->since.addSecs(-clockSlack)) {
            held.insert(key);
            continue;
        }
        // Mail from a blocked sender is on its way to Junk.
        if (listed(m_blocked, r.fromAddress) && !listed(m_safe, r.fromAddress)) {
            continue;
        }
        const bool mine = own.contains(r.fromAddress.toLower());
        if (!mine) {
            held.insert(key);
        }
        if (!ready) {
            continue;
        }
        Work &w = (*work)[c->id];
        w.conversation = *c;
        if (mine) {
            w.own.append(r);
        } else {
            w.rows.append(r);
            m_mutedBusy.insert(key);
            m_pendingGone.insert(key);
        }
    }
    if (work->isEmpty()) {
        return held;
    }
    const QString inbox = inboxRows.first().folder;
    run([this, accountId, inbox, work]() {
        CamelFolder *folder = folderSync(accountId, inbox, nullptr);
        CamelFolder *sent = nullptr;
        for (Work &w : *work) {
            const qint64 since = w.conversation.since.toSecsSinceEpoch();
            // The person's own reply unmutes it, wherever they wrote it: a
            // copy to themselves, or on another device, which Sent tells.
            for (const MessageRow &r : std::as_const(w.own)) {
                if (CamelMessageInfo *mi = folder ? camel_folder_get_message_info(folder, r.uid.toUtf8().constData()) : nullptr) {
                    w.replied = w.replied || camel_message_info_get_date_sent(mi) >= since;
                    g_object_unref(mi);
                }
            }
            if (w.replied || w.rows.isEmpty()) {
                continue;
            }
            if (!sent && (sent = roleFolderSync(accountId, QStringLiteral("sent"), nullptr))) {
                camel_folder_refresh_info_sync(sent, nullptr, nullptr);
            }
            const QByteArray later = "(match-all (> (get-sent-date) " + QByteArray::number(since - 1) + "))";
            if (GPtrArray *uids = sent ? camel_folder_search_by_expression(sent, later.constData(), nullptr, nullptr) : nullptr) {
                for (guint i = 0; i < uids->len && !w.replied; ++i) {
                    if (CamelMessageInfo *mi = camel_folder_get_message_info(sent, static_cast<const char *>(uids->pdata[i]))) {
                        w.replied = w.conversation.has(0, referencesOf(mi));
                        g_object_unref(mi);
                    }
                }
                camel_folder_search_free(sent, uids);
            }
            if (w.replied || !folder) {
                continue;
            }
            // Read before it moves, so the copy in Archive is read too.
            for (const MessageRow &r : std::as_const(w.rows)) {
                camel_folder_set_message_flags(folder, r.uid.toUtf8().constData(), CAMEL_MESSAGE_SEEN, CAMEL_MESSAGE_SEEN);
            }
            camel_folder_synchronize_sync(folder, FALSE, nullptr, nullptr);
        }
    }, [this, accountId, inbox, work]() {
        QList<MessageRow> loud;
        QStringList quiet;
        bool learned = false;
        for (const Work &w : std::as_const(*work)) {
            for (const MessageRow &r : w.rows) {
                m_mutedBusy.remove(r.key());
                m_pendingGone.remove(r.key());
            }
            if (w.replied) {
                unmute(w.conversation.id);
            }
            MutedConversation *c = m_muted.byId(w.conversation.id);
            if (!c) {
                loud += w.rows;
                continue;
            }
            for (const MessageRow &r : w.own + w.rows) {
                c->seen.insert(seenId(r));
                if (r.messageId != 0) {
                    c->ids.insert(r.messageId);
                }
                for (quint64 id : r.references) {
                    if (id != 0) {
                        c->ids.insert(id);
                    }
                }
                c->last = QDateTime::currentDateTime();
                learned = true;
            }
            for (const MessageRow &r : w.rows) {
                quiet.append(r.key());
            }
        }
        if (learned) {
            m_muted.save();
            mutedMoved();
        }
        if (!m_live.contains(accountId)) {
            return;
        }
        // Read already, before Camel has said so.
        if (const auto rows = m_folderRows.find(accountId + keySep + inbox); rows != m_folderRows.end()) {
            for (MessageRow &r : *rows) {
                r.unread = r.unread && !quiet.contains(r.key());
            }
        }
        if (!quiet.isEmpty() && !roleFullName(accountId, QStringLiteral("archive")).isEmpty()) {
            m_quiet = true;
            transfer(quiet, QStringLiteral("archive"), {}, false);
            m_quiet = false;
        }
        if (!searching() && onView(accountId, inbox)) {
            showFolderRows();
        }
        countFolder(accountId, inbox);
        if (!loud.isEmpty()) {
            takeArrived(accountId, loud);
        }
    });
    return held;
}
