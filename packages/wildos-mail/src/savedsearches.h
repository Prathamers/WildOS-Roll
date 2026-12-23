#pragma once

#include <QList>
#include <QString>
#include <QVariantMap>

// A search kept under a name: its words and what narrowed it, as
// MailEngine's searchOptions hold that.
struct SavedSearch {
    QString id;
    // Empty for one Mail offers that hasn't been renamed, so its name is in
    // whatever language Mail is.
    QString name;
    // unread, flagged or attachments for one Mail offers.
    QString ready;
    QString text;
    QVariantMap options;

    QString title() const;
};

// The searches in the folder pane, in its order, in searches.json beside
// the rules.
class SavedSearches
{
public:
    // The group's heading in the folder model, where accounts have their id.
    static const QString group;

    void load();
    const QList<SavedSearch> &all() const
    {
        return m_list;
    }
    const SavedSearch *find(const QString &id) const;
    // Some message text is looked for, which arrives after the message.
    bool haveWords() const;
    void add(const SavedSearch &search);
    void rename(const QString &id, const QString &name);
    void remove(const QString &id);
    void move(const QString &id, int to);
    // Those that look only in a folder of an account that has gone.
    void removeAccount(const QString &accountId);
    void folderRenamed(const QString &accountId, const QString &from, const QString &to, const QString &label);

private:
    void save() const;

    QList<SavedSearch> m_list;
};
