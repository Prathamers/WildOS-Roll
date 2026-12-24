#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <QtQml/qqmlregistration.h>

// One line of the folder pane: an account (or Favourites) heading, a folder
// under it, a saved search (its id as fullName), or the "Create new folder"
// link at the end of an account.
struct FolderEntry {
    enum Kind { Header, Folder, Create, Search };
    Kind kind = Folder;
    // Empty for Favourites, which gather the same folder from every account.
    QString accountId;
    QString fullName;
    QString displayName;
    // inbox, drafts, sent, archive, trash, junk, outbox or folder
    QString role;
    int depth = 0;
    int unread = 0;
    int total = 0;
    bool expanded = true;
    // A folder with others in it, which can be closed.
    bool parent = false;
};

// An account's folders with each one's own under it, whatever order the
// server lists them in, and those in closed folders left out. A closed
// folder counts the unread mail it hides.
QList<FolderEntry> nestFolders(const QList<FolderEntry> &folders, const std::function<bool(const QString &fullName)> &closed);

class FolderModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Mail makes these itself")

public:
    enum Roles {
        KindRole = Qt::UserRole + 1,
        AccountRole,
        FullNameRole,
        NameRole,
        FolderRoleRole,
        DepthRole,
        UnreadRole,
        ExpandedRole,
        ParentRole,
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void reset(const QList<FolderEntry> &entries);
    // The row of an account's heading, for keeping the keyboard on it.
    Q_INVOKABLE int headerRow(const QString &accountId) const;
    const QList<FolderEntry> &entries() const
    {
        return m_entries;
    }

private:
    QList<FolderEntry> m_entries;
};

// A message as the list shows it, read from Camel's summary so the list
// never waits for the network.
struct MessageRow {
    QString accountId;
    QString folder;
    QString uid;
    QString fromName;
    QString fromAddress;
    QString to;
    QString subject;
    QString preview;
    QDateTime date;
    bool unread = false;
    bool flagged = false;
    bool pinned = false;
    bool attachment = false;
    bool draft = false;
    // From a mailing list, which never gets an automatic reply.
    bool list = false;
    // Sent to many at once (List-Unsubscribe, Precedence: bulk), for Other.
    bool bulk = false;
    // Sent mail and drafts are listed by who they're to, as in Outlook.
    bool outgoing = false;
    QString toAddress;
    QDateTime snoozedUntil;
    // Bytes, for sorting by size and for rules that look at size.
    qint64 size = 0;
    // The message's keywords (IMAP keywords, Camel's user flags); those that
    // name a category show as coloured tags.
    QStringList keywords;
    // A dated follow-up flag (Camel's "due-by" tag, as Evolution writes it).
    QDateTime due;
    // Camel's hash of the Message-ID header, 0 when there is none: the same
    // message filed under several Gmail labels has the same one.
    quint64 messageId = 0;
    // For conversations, read with the rest off the GUI thread: the hashes
    // of the Message-IDs it answers (References and In-Reply-To), the
    // subject without its Re: and Fw:, whether it had one, and everyone on
    // it (hashed addresses).
    QList<quint64> references;
    QString topic;
    bool reply = false;
    QList<uint> people;
    // The conversation it is in, 0 when conversations are off or it hasn't
    // been worked out yet.
    quint64 thread = 0;
    // From Sent, shown only inside a conversation of the folder on view.
    bool companion = false;

    bool operator==(const MessageRow &) const = default;

    QString key() const
    {
        return accountId + QLatin1Char('\x1f') + folder + QLatin1Char('\x1f') + uid;
    }
};

class MessageModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Mail makes these itself")
    // The list's filter button: all, unread, flagged or attachments. One
    // list, newest first, no conversations: the classic Outlook view.
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    // Settings > Mail > Group messages into conversations, off by default:
    // one row per conversation, showing its newest message, with a chevron
    // that opens the rest of it under the row.
    Q_PROPERTY(bool conversations READ conversations WRITE setConversations NOTIFY conversationsChanged)
    // Goes up whenever which messages make up a conversation may have
    // changed, for the reading pane's stack.
    Q_PROPERTY(int threadRevision READ threadRevision NOTIFY threadsChanged)
    // The list header's Sort menu, as Outlook's: date, from, subject, size,
    // flagged first or unread first, newest or oldest on top. Kept for each
    // folder; sortScope names the folder on view.
    Q_PROPERTY(QString sortBy READ sortBy WRITE setSortBy NOTIFY sortChanged)
    Q_PROPERTY(bool oldestFirst READ oldestFirst WRITE setOldestFirst NOTIFY sortChanged)
    Q_PROPERTY(QString sortScope READ sortScope WRITE setSortScope NOTIFY sortChanged)
    // [{name, colour}]: the categories messages can carry, in order.
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)

public:
    enum Roles {
        KeyRole = Qt::UserRole + 1,
        FromRole,
        FromAddressRole,
        InitialsRole,
        AvatarRole,
        SubjectRole,
        PreviewRole,
        TimeRole,
        SectionRole,
        UnreadRole,
        FlaggedRole,
        PinnedRole,
        AttachmentRole,
        DraftRole,
        FolderNameRole,
        AccountRole,
        ThreadCountRole,
        CategoriesRole,
        SizeRole,
        SelectedRole,
        // 1 for a message shown under its conversation's row, else 0.
        ThreadLevelRole,
        ThreadOpenRole,
        // A message from Sent shown in a conversation of another folder.
        OtherFolderRole,
        MutedRole,
    };

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filter() const
    {
        return m_filter;
    }
    void setFilter(const QString &filter);
    int total() const
    {
        return m_all.size() - m_companions;
    }
    bool conversations() const
    {
        return m_conversations;
    }
    void setConversations(bool on);
    static QString topic(const QString &subject);
    int threadRevision() const
    {
        return m_threadRevision;
    }
    // Keys with each conversation's row standing for every message in it
    // from the folders on view (not Sent's), so Delete, Move, Archive and
    // Mark read take the whole conversation. A message opened under its
    // conversation's row stands for itself.
    QStringList conversationKeys(const QStringList &keys) const;
    // The messages of the conversation a row shows, newest first, Sent's
    // included; any other message on its own.
    Q_INVOKABLE QStringList conversationOf(const QString &key) const;
    // Opens or closes the conversation a row belongs to.
    Q_INVOKABLE void toggleThread(const QString &key);
    Q_INVOKABLE bool threadOpen(const QString &key) const;
    // The row a conversation shows as, for a message opened under it.
    Q_INVOKABLE QString threadHead(const QString &key) const;
    // Sender, snippet and time, for a message folded up in the reading
    // pane.
    Q_INVOKABLE QVariantMap brief(const QString &key) const;

    QString sortBy() const
    {
        return m_sortBy;
    }
    void setSortBy(const QString &by);
    bool oldestFirst() const
    {
        return m_oldestFirst;
    }
    void setOldestFirst(bool oldest);
    QString sortScope() const
    {
        return m_sortScope;
    }
    void setSortScope(const QString &scope);

    QVariantList categories() const
    {
        return m_categories;
    }
    Q_INVOKABLE void addCategory(const QString &name, const QString &colour);
    Q_INVOKABLE void removeCategory(const QString &name);
    Q_INVOKABLE void setCategoryColour(const QString &name, const QString &colour);
    // [{name, colour}] for one message, for the reading pane.
    Q_INVOKABLE QVariantList categoriesOf(const QString &key) const;
    Q_INVOKABLE bool hasCategory(const QString &key, const QString &name) const;
    // The keyword a category is stored as on the message. IMAP keywords are
    // plain ASCII words, so other names are written as a hex form that only
    // Wild OS reads back.
    static QString keywordFor(const QString &name);

    // Replaces every row; keeps the view where it was when the same rows
    // come back with a flag changed.
    void reset(const QList<MessageRow> &rows);
    const MessageRow *row(const QString &key) const;
    // Changes shown at once, before the server has done them; the next
    // reload from Camel confirms or corrects them.
    void removeKeys(const QStringList &keys);
    void updateRow(const QString &key, const std::function<void(MessageRow &)> &change);
    // The selected messages, which rows read as isSelected. Only the rows
    // whose state changed are told.
    void setSelection(const QStringList &keys);
    // When the first snoozed message still held back is due, so a timer
    // can bring it back then and not before.
    QDateTime nextSnoozeEnd() const;
    const MessageRow *rowAt(int index) const;
    Q_INVOKABLE int indexOf(const QString &key) const;
    Q_INVOKABLE QString keyAt(int index) const;
    // As the row shows it: a conversation is unread or flagged when any
    // message in it is.
    Q_INVOKABLE bool unreadAt(int index) const
    {
        return data(this->index(index), UnreadRole).toBool();
    }
    Q_INVOKABLE bool flaggedAt(int index) const
    {
        return data(this->index(index), FlaggedRole).toBool();
    }
    // The row after (or before, at the end) the one going away, for moving
    // the selection along when a message is deleted or archived.
    // The message the selection moves to when this one leaves the list:
    // the one below it, or above when previousFirst (Settings > Layout >
    // After deleting or archiving).
    QString neighbour(const QString &key, bool previousFirst = false) const;

    // How a folder is named in search results.
    std::function<QString(const QString &accountId, const QString &folder)> folderName;
    // Rows the list shows besides the filter's choice: Focused or Other.
    std::function<bool(const MessageRow &)> pivot;
    // Whether a message is in a muted conversation.
    std::function<bool(const MessageRow &)> muted;
    // A conversation was muted or unmuted: rows ask again.
    void mutedMoved();
    // Applies the filter and pivot again after the pivot changed.
    void refilter();

    static QString initials(const QString &name);
    // The same sender gets the same colour every time Mail opens.
    static int colourOf(const QString &address);
    static QString timeLabel(const QDateTime &date);
    static QString sectionOf(const QDateTime &date, bool pinned);

Q_SIGNALS:
    void filterChanged();
    void conversationsChanged();
    void threadsChanged();
    void countChanged();
    void sortChanged();
    void categoriesChanged();

private:
    // A conversation's messages (places in m_all), newest first, and the
    // one its row shows, or -1 when none of them passes the filter.
    struct ThreadInfo {
        QList<int> members;
        int head = -1;
    };
    using Threads = QHash<quint64, ThreadInfo>;
    // What a row shows of its conversation, to tell when it must redraw.
    struct Look {
        int count = 1;
        bool unread = false;
        bool flagged = false;
        bool attachment = false;
        int level = 0;
        QDateTime headDate;
        bool operator==(const Look &) const = default;
    };
    Look lookOf(const QList<MessageRow> &rows, const Threads &threads, int at) const;
    const ThreadInfo *threadOf(int at) const;
    void applyFilter();
    // The rows of `rows` the list shows, in order, with each conversation's
    // messages when conversations are on.
    QList<int> filterRows(const QList<MessageRow> &rows, Threads *threads) const;
    // Shows rows already in order, changing only what changed.
    void show(const QList<MessageRow> &sorted);
    void threadsMoved();
    // m_all, with each row's key worked out once and an index from key to
    // place, so finding a row never walks the list.
    void setAll(const QList<MessageRow> &rows);
    void reindexVisible();
    void announceRows(const QList<int> &rows, const QList<int> &roles = {});
    bool before(const MessageRow &a, const MessageRow &b) const;
    QString sectionFor(const MessageRow &r) const;
    QVariantList categoriesFor(const MessageRow &r) const;
    void resort();
    void loadSort();
    void saveCategories();

    QString m_sortBy = QStringLiteral("date");
    bool m_oldestFirst = false;
    QString m_sortScope;
    QVariantList m_categories;

    QString m_filter = QStringLiteral("all");
    bool m_conversations = false;
    Threads m_threads;
    // Conversations opened in the list.
    QSet<quint64> m_open;
    int m_threadRevision = 0;
    QList<MessageRow> m_all;
    int m_companions = 0;
    QList<QString> m_keys;
    QHash<QString, int> m_index;
    QList<int> m_visible;
    // For each row of m_all, where it is in m_visible, or -1.
    QList<int> m_shownAt;
    QSet<QString> m_selected;
};
