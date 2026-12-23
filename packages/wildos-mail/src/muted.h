#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

// A conversation whose new messages stay out of the way. It is known by the
// Message-IDs in it, as Camel's hashes of them, and never by its subject.
struct MutedConversation {
    QString id;
    QString accountId;
    QString subject;
    // Muted at, and the last time a message came in it.
    QDateTime since;
    QDateTime last;
    // Every message known to be in it, and every one those answer.
    QSet<quint64> ids;
    // Messages already dealt with: one the person takes back out of Archive,
    // or that a new copy of the mailbox brings again, is left alone.
    QSet<quint64> seen;

    bool has(quint64 messageId, const QList<quint64> &references) const;
};

// The muted conversations of every account, in muted.json beside the rules.
class MutedConversations
{
public:
    void load();
    void save();
    bool holds(const QString &accountId) const
    {
        return m_index.contains(accountId);
    }
    const QList<MutedConversation> &all() const
    {
        return m_list;
    }
    // The one a message belongs to, or null.
    const MutedConversation *find(const QString &accountId, quint64 messageId, const QList<quint64> &references) const;
    MutedConversation *byId(const QString &id);
    // Takes in any it overlaps, which are the same conversation.
    void add(MutedConversation conversation);
    bool remove(const QString &id);
    bool removeAccount(const QString &accountId);
    // After ids were added to one through byId.
    void reindex();

private:
    void prune();

    QList<MutedConversation> m_list;
    QHash<QString, QHash<quint64, int>> m_index;
};
