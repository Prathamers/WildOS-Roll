#include "models.h"
#include "formats.h"

#include <QLocale>
#include <QRegularExpression>
#include <QSettings>

#include <algorithm>

QList<FolderEntry> nestFolders(const QList<FolderEntry> &folders, const std::function<bool(const QString &)> &closed)
{
    QHash<QString, int> places;
    for (int i = 0; i < folders.size(); ++i) {
        places.insert(folders.at(i).fullName, i);
    }
    // -1 holds the ones at the top. Sent items and the like stay there even
    // on servers that keep every folder inside the Inbox. A folder that
    // can't be opened isn't listed, so what it holds goes to the next one up.
    QHash<int, QList<int>> inside;
    for (int i = 0; i < folders.size(); ++i) {
        int parent = -1;
        if (folders.at(i).role == QLatin1String("folder")) {
            QString path = folders.at(i).fullName;
            for (int slash = path.lastIndexOf(QLatin1Char('/')); slash > 0 && parent < 0; slash = path.lastIndexOf(QLatin1Char('/'))) {
                path.truncate(slash);
                parent = places.value(path, -1);
            }
        }
        inside[parent].append(i);
    }
    QList<FolderEntry> out;
    std::function<int(int, int, bool)> add = [&](int from, int depth, bool shown) {
        int unread = 0;
        const QList<int> list = inside.value(from);
        for (int i : list) {
            FolderEntry e = folders.at(i);
            e.depth = depth;
            e.parent = inside.contains(i);
            e.expanded = !(e.parent && closed(e.fullName));
            const int at = out.size();
            if (shown) {
                out.append(e);
            }
            const int hidden = add(i, depth + 1, shown && e.expanded);
            if (shown && !e.expanded) {
                out[at].unread += hidden;
            }
            unread += e.unread + hidden;
        }
        return unread;
    };
    add(-1, 0, true);
    return out;
}

int FolderModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_entries.size();
}

QVariant FolderModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size()) {
        return {};
    }
    const FolderEntry &e = m_entries.at(index.row());
    switch (role) {
    case KindRole:
        return e.kind == FolderEntry::Header ? QStringLiteral("header") : e.kind == FolderEntry::Create ? QStringLiteral("create")
            : e.kind == FolderEntry::Search ? QStringLiteral("search") : QStringLiteral("folder");
    case AccountRole:
        return e.accountId;
    case FullNameRole:
        return e.fullName;
    case NameRole:
        return e.displayName;
    case FolderRoleRole:
        return e.role;
    case DepthRole:
        return e.depth;
    case UnreadRole:
        // Drafts and the Outbox count what is in them, the way the design
        // shows "Drafts 1"; everything else counts unread mail.
        return e.role == QLatin1String("drafts") || e.role == QLatin1String("outbox") ? e.total : e.unread;
    case ExpandedRole:
        return e.expanded;
    case ParentRole:
        return e.parent;
    }
    return {};
}

QHash<int, QByteArray> FolderModel::roleNames() const
{
    return {
        {KindRole, "kind"},
        {AccountRole, "accountId"},
        {FullNameRole, "fullName"},
        {NameRole, "name"},
        {FolderRoleRole, "folderRole"},
        {DepthRole, "depth"},
        {UnreadRole, "count"},
        {ExpandedRole, "expanded"},
        {ParentRole, "hasFolders"},
    };
}

int FolderModel::headerRow(const QString &accountId) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).kind == FolderEntry::Header && m_entries.at(i).accountId == accountId) {
            return i;
        }
    }
    return -1;
}

namespace
{
QString entryKey(const FolderEntry &e)
{
    return QString::number(int(e.kind)) + QLatin1Char('\x1f') + e.accountId + QLatin1Char('\x1f') + e.fullName;
}
}

void FolderModel::reset(const QList<FolderEntry> &entries)
{
    QStringList oldKeys, newKeys;
    for (const FolderEntry &e : std::as_const(m_entries)) {
        oldKeys.append(entryKey(e));
    }
    for (const FolderEntry &e : entries) {
        newKeys.append(entryKey(e));
    }
    const QSet<QString> oldSet(oldKeys.cbegin(), oldKeys.cend());
    const QSet<QString> newSet(newKeys.cbegin(), newKeys.cend());
    QStringList oldCommon, newCommon;
    for (const QString &k : std::as_const(oldKeys)) {
        if (newSet.contains(k)) {
            oldCommon.append(k);
        }
    }
    for (const QString &k : std::as_const(newKeys)) {
        if (oldSet.contains(k)) {
            newCommon.append(k);
        }
    }
    // Folders shown or hidden under an account (opening or closing it, a
    // folder made or deleted) come and go in place, so the pane can slide
    // them in; anything else, such as accounts changing order, starts over.
    if (m_entries.isEmpty() || oldCommon != newCommon || oldSet.size() != oldKeys.size() || newSet.size() != newKeys.size()) {
        beginResetModel();
        m_entries = entries;
        endResetModel();
        return;
    }
    for (int i = m_entries.size() - 1; i >= 0;) {
        if (newSet.contains(oldKeys.at(i))) {
            --i;
            continue;
        }
        int first = i;
        while (first > 0 && !newSet.contains(oldKeys.at(first - 1))) {
            --first;
        }
        beginRemoveRows({}, first, i);
        m_entries.remove(first, i - first + 1);
        endRemoveRows();
        i = first - 1;
    }
    for (int j = 0; j < entries.size();) {
        if (oldSet.contains(newKeys.at(j))) {
            ++j;
            continue;
        }
        int last = j;
        while (last + 1 < entries.size() && !oldSet.contains(newKeys.at(last + 1))) {
            ++last;
        }
        beginInsertRows({}, j, last);
        for (int k = j; k <= last; ++k) {
            m_entries.insert(k, entries.at(k));
        }
        endInsertRows();
        j = last + 1;
    }
    // The rows left are the same ones in the same places: counts, names and
    // whether an account is open may have changed.
    int first = -1;
    int last = -1;
    for (int j = 0; j < entries.size(); ++j) {
        const FolderEntry &was = m_entries.at(j);
        const FolderEntry &now = entries.at(j);
        if (was.unread != now.unread || was.total != now.total || was.displayName != now.displayName || was.expanded != now.expanded
            || was.role != now.role || was.depth != now.depth) {
            first = first < 0 ? j : first;
            last = j;
        }
    }
    m_entries = entries;
    if (first >= 0) {
        Q_EMIT dataChanged(index(first), index(last));
    }
}

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    QSettings settings;
    m_conversations = settings.value(QStringLiteral("mail/conversations"), false).toBool();
    m_categories = settings.value(QStringLiteral("mail/categories")).toList();
    if (!settings.contains(QStringLiteral("mail/categories"))) {
        // Outlook's colours for a new mailbox's first few categories.
        const QList<QPair<QString, QString>> defaults = {
            {tr("Personal"), QStringLiteral("#2f5fd6")},
            {tr("Work"), QStringLiteral("#3a9d6a")},
            {tr("To do"), QStringLiteral("#c98a12")},
            {tr("Family"), QStringLiteral("#8a5bd6")},
            {tr("Bills"), QStringLiteral("#d9534f")},
        };
        for (const auto &[name, colour] : defaults) {
            m_categories.append(QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("colour"), colour}});
        }
    }
}

QString MessageModel::keywordFor(const QString &name)
{
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9 _.-]+$"));
    if (plain.match(name).hasMatch()) {
        return QString(name).replace(QLatin1Char(' '), QLatin1Char('_'));
    }
    return QStringLiteral("wildos-cat-") + QString::fromLatin1(name.toUtf8().toHex());
}

QVariantList MessageModel::categoriesFor(const MessageRow &r) const
{
    QVariantList out;
    if (r.keywords.isEmpty()) {
        return out;
    }
    for (const QVariant &c : m_categories) {
        const QVariantMap m = c.toMap();
        if (r.keywords.contains(keywordFor(m.value(QStringLiteral("name")).toString()))) {
            out.append(m);
        }
    }
    return out;
}

QVariantList MessageModel::categoriesOf(const QString &key) const
{
    const MessageRow *r = row(key);
    return r ? categoriesFor(*r) : QVariantList();
}

bool MessageModel::hasCategory(const QString &key, const QString &name) const
{
    const MessageRow *r = row(key);
    return r && r->keywords.contains(keywordFor(name));
}

void MessageModel::saveCategories()
{
    QSettings().setValue(QStringLiteral("mail/categories"), m_categories);
    Q_EMIT categoriesChanged();
    if (!m_visible.isEmpty()) {
        Q_EMIT dataChanged(index(0), index(m_visible.size() - 1), {CategoriesRole});
    }
}

void MessageModel::addCategory(const QString &name, const QString &colour)
{
    const QString clean = name.simplified();
    if (clean.isEmpty()) {
        return;
    }
    for (const QVariant &c : std::as_const(m_categories)) {
        if (c.toMap().value(QStringLiteral("name")).toString().compare(clean, Qt::CaseInsensitive) == 0) {
            return;
        }
    }
    m_categories.append(QVariantMap{{QStringLiteral("name"), clean}, {QStringLiteral("colour"), colour}});
    saveCategories();
}

void MessageModel::removeCategory(const QString &name)
{
    for (int i = 0; i < m_categories.size(); ++i) {
        if (m_categories.at(i).toMap().value(QStringLiteral("name")).toString() == name) {
            m_categories.removeAt(i);
            if (m_filter == QStringLiteral("category:") + name) {
                setFilter(QStringLiteral("all"));
            }
            saveCategories();
            return;
        }
    }
}

void MessageModel::setCategoryColour(const QString &name, const QString &colour)
{
    for (QVariant &c : m_categories) {
        QVariantMap m = c.toMap();
        if (m.value(QStringLiteral("name")).toString() == name) {
            m.insert(QStringLiteral("colour"), colour);
            c = m;
            saveCategories();
            return;
        }
    }
}

void MessageModel::loadSort()
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("mail-sort"));
    const QString id = QString::fromLatin1(m_sortScope.toUtf8().toHex());
    m_sortBy = settings.value(id + QStringLiteral("/by"), QStringLiteral("date")).toString();
    m_oldestFirst = settings.value(id + QStringLiteral("/oldest"), false).toBool();
}

void MessageModel::setSortScope(const QString &scope)
{
    if (scope == m_sortScope) {
        return;
    }
    m_sortScope = scope;
    const QString by = m_sortBy;
    const bool oldest = m_oldestFirst;
    loadSort();
    if (by != m_sortBy || oldest != m_oldestFirst) {
        resort();
    }
    Q_EMIT sortChanged();
}

void MessageModel::setSortBy(const QString &by)
{
    if (by == m_sortBy) {
        return;
    }
    m_sortBy = by;
    QSettings().setValue(QStringLiteral("mail-sort/") + QString::fromLatin1(m_sortScope.toUtf8().toHex()) + QStringLiteral("/by"), by);
    resort();
    Q_EMIT sortChanged();
}

void MessageModel::setOldestFirst(bool oldest)
{
    if (oldest == m_oldestFirst) {
        return;
    }
    m_oldestFirst = oldest;
    QSettings().setValue(QStringLiteral("mail-sort/") + QString::fromLatin1(m_sortScope.toUtf8().toHex()) + QStringLiteral("/oldest"), oldest);
    resort();
    Q_EMIT sortChanged();
}

// Pinned messages stay on top whatever the order, as in Outlook; within
// any other order the newest (or oldest) come first.
bool MessageModel::before(const MessageRow &a, const MessageRow &b) const
{
    if (a.pinned != b.pinned) {
        return a.pinned;
    }
    if (m_sortBy == QLatin1String("flagged") && a.flagged != b.flagged) {
        return a.flagged;
    }
    if (m_sortBy == QLatin1String("unread") && a.unread != b.unread) {
        return a.unread;
    }
    if (m_sortBy == QLatin1String("from")) {
        const QString x = (a.outgoing ? a.to : a.fromName.isEmpty() ? a.fromAddress : a.fromName).toLower();
        const QString y = (b.outgoing ? b.to : b.fromName.isEmpty() ? b.fromAddress : b.fromName).toLower();
        if (x != y) {
            return x.localeAwareCompare(y) < 0;
        }
    } else if (m_sortBy == QLatin1String("subject")) {
        const QString x = a.topic.isNull() ? topic(a.subject) : a.topic;
        const QString y = b.topic.isNull() ? topic(b.subject) : b.topic;
        if (x != y) {
            return x.localeAwareCompare(y) < 0;
        }
    } else if (m_sortBy == QLatin1String("size") && a.size != b.size) {
        return a.size > b.size;
    }
    return m_oldestFirst ? a.date < b.date : a.date > b.date;
}

// Sections follow the order: days for date, each sender for From, Flagged
// or Unread ahead of the days for those, and none for subject and size.
QString MessageModel::sectionFor(const MessageRow &r) const
{
    if (r.pinned) {
        return sectionOf(r.date, true);
    }
    if (m_sortBy == QLatin1String("from")) {
        return r.outgoing ? r.to : r.fromName.isEmpty() ? r.fromAddress : r.fromName;
    }
    if (m_sortBy == QLatin1String("subject") || m_sortBy == QLatin1String("size")) {
        return QString();
    }
    if (m_sortBy == QLatin1String("flagged") && r.flagged) {
        return tr("Flagged");
    }
    if (m_sortBy == QLatin1String("unread") && r.unread) {
        return tr("Unread");
    }
    return sectionOf(r.date, false);
}

void MessageModel::resort()
{
    QList<MessageRow> sorted = m_all;
    std::stable_sort(sorted.begin(), sorted.end(), [this](const MessageRow &a, const MessageRow &b) {
        return before(a, b);
    });
    beginResetModel();
    setAll(sorted);
    applyFilter();
    endResetModel();
}

void MessageModel::setConversations(bool on)
{
    if (on == m_conversations) {
        return;
    }
    m_conversations = on;
    m_open.clear();
    QSettings().setValue(QStringLiteral("mail/conversations"), on);
    beginResetModel();
    applyFilter();
    endResetModel();
    // The reading pane goes back to one message when they are turned off.
    ++m_threadRevision;
    Q_EMIT threadsChanged();
    Q_EMIT conversationsChanged();
    Q_EMIT countChanged();
}

const MessageModel::ThreadInfo *MessageModel::threadOf(int at) const
{
    if (!m_conversations || at < 0 || at >= m_all.size()) {
        return nullptr;
    }
    const quint64 id = m_all.at(at).thread;
    if (id == 0) {
        return nullptr;
    }
    const auto it = m_threads.constFind(id);
    return it == m_threads.cend() ? nullptr : &*it;
}

MessageModel::Look MessageModel::lookOf(const QList<MessageRow> &rows, const Threads &threads, int at) const
{
    const MessageRow &r = rows.at(at);
    Look look;
    look.unread = r.unread;
    look.flagged = r.flagged;
    look.attachment = r.attachment;
    if (!m_conversations || r.thread == 0) {
        return look;
    }
    const auto it = threads.constFind(r.thread);
    if (it == threads.cend()) {
        return look;
    }
    if (it->head != at) {
        look.level = 1;
        look.count = 0;
        if (it->head >= 0) {
            look.headDate = rows.at(it->head).date;
        }
        return look;
    }
    look.count = int(it->members.size());
    for (int m : it->members) {
        const MessageRow &o = rows.at(m);
        look.unread = look.unread || o.unread;
        look.flagged = look.flagged || o.flagged;
        look.attachment = look.attachment || o.attachment;
    }
    return look;
}

QStringList MessageModel::conversationKeys(const QStringList &keys) const
{
    if (!m_conversations) {
        return keys;
    }
    QStringList out;
    QSet<QString> seen;
    const auto add = [&](const QString &k) {
        if (!seen.contains(k)) {
            seen.insert(k);
            out.append(k);
        }
    };
    for (const QString &key : keys) {
        const int at = m_index.value(key, -1);
        const ThreadInfo *t = threadOf(at);
        if (!t || t->head != at) {
            add(key);
            continue;
        }
        for (int m : t->members) {
            if (!m_all.at(m).companion) {
                add(m_keys.at(m));
            }
        }
    }
    return out;
}

QStringList MessageModel::conversationOf(const QString &key) const
{
    if (key.isEmpty()) {
        return {};
    }
    const int at = m_index.value(key, -1);
    const ThreadInfo *t = threadOf(at);
    if (!t || t->head != at || t->members.size() < 2) {
        return {key};
    }
    QStringList out;
    out.reserve(t->members.size());
    for (int m : t->members) {
        out.append(m_keys.at(m));
    }
    return out;
}

bool MessageModel::threadOpen(const QString &key) const
{
    const MessageRow *r = row(key);
    return r && r->thread != 0 && m_open.contains(r->thread);
}

QString MessageModel::threadHead(const QString &key) const
{
    const ThreadInfo *t = threadOf(m_index.value(key, -1));
    return t && t->head >= 0 ? m_keys.at(t->head) : key;
}

void MessageModel::toggleThread(const QString &key)
{
    const ThreadInfo *t = threadOf(m_index.value(key, -1));
    if (!t || t->members.size() < 2) {
        return;
    }
    const quint64 id = row(key)->thread;
    if (!m_open.remove(id)) {
        m_open.insert(id);
    }
    const QList<MessageRow> rows = m_all;
    show(rows);
    if (const int h = m_shownAt.value(m_threads.value(id).head, -1); h >= 0) {
        Q_EMIT dataChanged(index(h), index(h), {ThreadOpenRole});
    }
}

QVariantMap MessageModel::brief(const QString &key) const
{
    const MessageRow *r = row(key);
    if (!r) {
        return {};
    }
    return {{QStringLiteral("from"), r->fromName.isEmpty() ? r->fromAddress : r->fromName},
            {QStringLiteral("fromAddress"), r->fromAddress},
            {QStringLiteral("initials"), initials(r->fromName.isEmpty() ? r->fromAddress : r->fromName)},
            {QStringLiteral("avatar"), colourOf(r->fromAddress)},
            {QStringLiteral("preview"), r->preview},
            {QStringLiteral("time"), timeLabel(r->date)},
            {QStringLiteral("unread"), r->unread},
            {QStringLiteral("draft"), r->draft}};
}

void MessageModel::threadsMoved()
{
    if (m_conversations) {
        ++m_threadRevision;
        Q_EMIT threadsChanged();
    }
}

// The subject without its Re:, Fw: and their translations, which is how
// Outlook decides two messages belong to one conversation.
QString MessageModel::topic(const QString &subject)
{
    static const QRegularExpression prefix(QStringLiteral(R"(^\s*((re|fw|fwd|aw|wg|sv|vs|antw|tr|rif|r)\s*(\[\d+\])?\s*:\s*)+)"),
                                           QRegularExpression::CaseInsensitiveOption);
    QString t = subject;
    t.remove(prefix);
    return t.simplified().toLower();
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_visible.size();
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    const MessageRow *r = rowAt(index.row());
    if (!r) {
        return {};
    }
    const int at = m_visible.at(index.row());
    // Only a conversation's row looks through its messages; every other row
    // answers from its own.
    const ThreadInfo *thread = threadOf(at);
    const bool child = thread && thread->head != at;
    const bool head = thread && thread->head == at && thread->members.size() > 1;
    switch (role) {
    case KeyRole:
        return m_keys.at(m_visible.at(index.row()));
    case FromRole:
        return r->draft || r->outgoing ? (r->to.isEmpty() ? tr("(No recipient)") : r->to) : r->fromName;
    case FromAddressRole:
        return r->outgoing ? r->toAddress : r->fromAddress;
    case InitialsRole:
        return r->outgoing ? initials(r->to.isEmpty() ? r->toAddress : r->to) : initials(r->fromName.isEmpty() ? r->fromAddress : r->fromName);
    case AvatarRole:
        return colourOf(r->outgoing ? r->toAddress : r->fromAddress);
    case SubjectRole:
        return r->subject.isEmpty() ? tr("(No subject)") : r->subject;
    case PreviewRole:
        return r->preview;
    case TimeRole:
        return timeLabel(r->date);
    case SectionRole:
        // A message opened under its conversation stays in the row's group.
        return child && thread->head >= 0 ? sectionFor(m_all.at(thread->head)) : sectionFor(*r);
    case UnreadRole:
        return head ? lookOf(m_all, m_threads, at).unread : r->unread;
    case FlaggedRole:
        return head ? lookOf(m_all, m_threads, at).flagged : r->flagged;
    case PinnedRole:
        return r->pinned;
    case AttachmentRole:
        return head ? lookOf(m_all, m_threads, at).attachment : r->attachment;
    case DraftRole:
        return r->draft;
    case FolderNameRole:
        return folderName ? folderName(r->accountId, r->folder) : r->folder;
    case AccountRole:
        return r->accountId;
    case ThreadCountRole:
        return child ? 0 : thread ? int(thread->members.size()) : 1;
    case ThreadLevelRole:
        return child ? 1 : 0;
    case ThreadOpenRole:
        return head && m_open.contains(r->thread);
    case OtherFolderRole:
        return r->companion;
    case MutedRole:
        return muted && muted(*r);
    case CategoriesRole:
        return categoriesFor(*r);
    case SizeRole:
        return r->size;
    case SelectedRole:
        return m_selected.contains(m_keys.at(m_visible.at(index.row())));
    }
    return {};
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {KeyRole, "key"},
        {FromRole, "from"},
        {FromAddressRole, "fromAddress"},
        {InitialsRole, "initials"},
        {AvatarRole, "avatar"},
        {SubjectRole, "subject"},
        {PreviewRole, "preview"},
        {TimeRole, "time"},
        {SectionRole, "section"},
        {UnreadRole, "unread"},
        {FlaggedRole, "flagged"},
        {PinnedRole, "pinned"},
        {AttachmentRole, "attachment"},
        {DraftRole, "draft"},
        {FolderNameRole, "folderName"},
        {AccountRole, "accountId"},
        {ThreadCountRole, "threadCount"},
        {CategoriesRole, "categories"},
        {SizeRole, "size"},
        {SelectedRole, "isSelected"},
        {ThreadLevelRole, "threadLevel"},
        {ThreadOpenRole, "threadOpen"},
        {OtherFolderRole, "otherFolder"},
        {MutedRole, "muted"},
    };
}

void MessageModel::setFilter(const QString &filter)
{
    if (filter == m_filter) {
        return;
    }
    m_filter = filter;
    beginResetModel();
    applyFilter();
    endResetModel();
    Q_EMIT filterChanged();
    Q_EMIT countChanged();
}

void MessageModel::mutedMoved()
{
    if (!m_visible.isEmpty()) {
        Q_EMIT dataChanged(index(0), index(m_visible.size() - 1), {MutedRole});
    }
}

void MessageModel::refilter()
{
    beginResetModel();
    applyFilter();
    endResetModel();
    Q_EMIT countChanged();
}

void MessageModel::setAll(const QList<MessageRow> &rows)
{
    m_all = rows;
    m_keys.clear();
    m_keys.reserve(m_all.size());
    m_index.clear();
    m_index.reserve(m_all.size());
    m_companions = 0;
    for (int i = 0; i < m_all.size(); ++i) {
        m_keys.append(m_all.at(i).key());
        m_index.insert(m_keys.constLast(), i);
        m_companions += m_all.at(i).companion ? 1 : 0;
    }
}

void MessageModel::reindexVisible()
{
    m_shownAt.fill(-1, m_all.size());
    for (int j = 0; j < m_visible.size(); ++j) {
        m_shownAt[m_visible.at(j)] = j;
    }
}

// One dataChanged for a run of neighbouring rows rather than one each.
void MessageModel::announceRows(const QList<int> &rows, const QList<int> &roles)
{
    int first = -1;
    int last = -1;
    for (int j : rows) {
        if (first >= 0 && j == last + 1) {
            last = j;
            continue;
        }
        if (first >= 0) {
            Q_EMIT dataChanged(index(first), index(last), roles);
        }
        first = last = j;
    }
    if (first >= 0) {
        Q_EMIT dataChanged(index(first), index(last), roles);
    }
}

void MessageModel::reset(const QList<MessageRow> &rows)
{
    QList<MessageRow> sorted = rows;
    std::stable_sort(sorted.begin(), sorted.end(), [this](const MessageRow &a, const MessageRow &b) {
        return before(a, b);
    });
    show(sorted);
}

void MessageModel::show(const QList<MessageRow> &sorted)
{
    Threads newThreads;
    const QList<int> newVisible = filterRows(sorted, &newThreads);
    QStringList newKeys;
    newKeys.reserve(newVisible.size());
    for (int v : newVisible) {
        newKeys.append(sorted.at(v).key());
    }
    QStringList oldKeys;
    oldKeys.reserve(m_visible.size());
    for (int v : std::as_const(m_visible)) {
        oldKeys.append(m_keys.at(v));
    }

    // Only rows whose shown details changed are redrawn. Telling the list
    // every row changed on every reload re-ran every delegate's bindings
    // many times a second while a big mailbox synced, which kept QML's
    // garbage collector busy enough to crash Qt 6.8.
    const auto differs = [&](const QString &key, int now) {
        const int was = m_index.value(key, -1);
        if (was < 0) {
            return false;
        }
        if (!(m_all.at(was) == sorted.at(now))) {
            return true;
        }
        if (!m_conversations) {
            return false;
        }
        return !(lookOf(m_all, m_threads, was) == lookOf(sorted, newThreads, now));
    };

    if (oldKeys == newKeys) {
        QList<int> changed;
        for (int j = 0; j < newKeys.size(); ++j) {
            if (differs(newKeys.at(j), newVisible.at(j))) {
                changed.append(j);
            }
        }
        setAll(sorted);
        m_visible = newVisible;
        m_threads = newThreads;
        reindexVisible();
        announceRows(changed);
        Q_EMIT countChanged();
        threadsMoved();
        return;
    }

    // Only the rows that came or went change in the list, so what is on
    // screen stays put, keeps its place and selection, and nothing is built
    // again. Search results and new mail arriving in any number are added
    // where they belong.
    const QSet<QString> newSet(newKeys.cbegin(), newKeys.cend());
    const QSet<QString> oldSet(oldKeys.cbegin(), oldKeys.cend());
    QStringList oldCommon, newCommon;
    for (const QString &k : std::as_const(oldKeys)) {
        if (newSet.contains(k)) {
            oldCommon.append(k);
        }
    }
    QList<int> commonVisible;
    for (int j = 0; j < newKeys.size(); ++j) {
        if (oldSet.contains(newKeys.at(j))) {
            newCommon.append(newKeys.at(j));
            commonVisible.append(newVisible.at(j));
        }
    }
    // Another folder or account, a reorder (a pin, a changed date), or many
    // rows going while others come: the list is replaced outright.
    // Animating hundreds of rows out while others come in would show both
    // at once.
    const qsizetype removed = oldKeys.size() - oldCommon.size();
    const qsizetype added = newKeys.size() - newCommon.size();
    if (oldCommon != newCommon || oldCommon.isEmpty() || (removed > 20 && added > 0)) {
        beginResetModel();
        setAll(sorted);
        m_visible = newVisible;
        m_threads = newThreads;
        reindexVisible();
        endResetModel();
        Q_EMIT countChanged();
        threadsMoved();
        return;
    }

    QList<int> changed;
    for (int j = 0; j < newKeys.size(); ++j) {
        if (oldSet.contains(newKeys.at(j)) && differs(newKeys.at(j), newVisible.at(j))) {
            changed.append(j);
        }
    }

    // Removals first, against the old rows, a run at a time.
    for (int i = m_visible.size() - 1; i >= 0;) {
        if (newSet.contains(oldKeys.at(i))) {
            --i;
            continue;
        }
        int first = i;
        while (first > 0 && !newSet.contains(oldKeys.at(first - 1))) {
            --first;
        }
        beginRemoveRows({}, first, i);
        m_visible.remove(first, i - first + 1);
        endRemoveRows();
        i = first - 1;
    }
    // The rows left are the same ones in the same order: point them at the
    // new data, then insert the new rows where they belong.
    setAll(sorted);
    m_visible = commonVisible;
    m_threads = newThreads;
    for (int j = 0; j < newKeys.size();) {
        if (oldSet.contains(newKeys.at(j))) {
            ++j;
            continue;
        }
        int last = j;
        while (last + 1 < newKeys.size() && !oldSet.contains(newKeys.at(last + 1))) {
            ++last;
        }
        beginInsertRows({}, j, last);
        for (int k = j; k <= last; ++k) {
            m_visible.insert(k, newVisible.at(k));
        }
        endInsertRows();
        j = last + 1;
    }
    reindexVisible();
    announceRows(changed);
    Q_EMIT countChanged();
    threadsMoved();
}

void MessageModel::removeKeys(const QStringList &keys)
{
    const QSet<QString> gone(keys.cbegin(), keys.cend());
    // An open conversation whose row goes takes the rest of its rows along,
    // Sent's included, though those stay in Sent.
    QSet<QString> hidden = gone;
    for (int v : std::as_const(m_visible)) {
        const ThreadInfo *t = threadOf(v);
        if (t && t->head >= 0 && t->head != v && gone.contains(m_keys.at(t->head))) {
            hidden.insert(m_keys.at(v));
        }
    }
    for (int i = m_visible.size() - 1; i >= 0;) {
        if (!hidden.contains(m_keys.at(m_visible.at(i)))) {
            --i;
            continue;
        }
        int first = i;
        while (first > 0 && hidden.contains(m_keys.at(m_visible.at(first - 1)))) {
            --first;
        }
        beginRemoveRows({}, first, i);
        m_visible.remove(first, i - first + 1);
        endRemoveRows();
        i = first - 1;
    }
    QList<MessageRow> kept;
    kept.reserve(m_all.size());
    QList<int> newIndex(m_all.size(), -1);
    for (int i = 0; i < m_all.size(); ++i) {
        if (!gone.contains(m_keys.at(i))) {
            newIndex[i] = kept.size();
            kept.append(m_all.at(i));
        }
    }
    for (int &v : m_visible) {
        v = newIndex.at(v);
    }
    setAll(kept);
    for (auto it = m_threads.begin(); it != m_threads.end();) {
        QList<int> members;
        for (int m : std::as_const(it->members)) {
            if (newIndex.at(m) >= 0) {
                members.append(newIndex.at(m));
            }
        }
        if (members.isEmpty()) {
            it = m_threads.erase(it);
            continue;
        }
        it->members = members;
        it->head = it->head >= 0 ? newIndex.at(it->head) : -1;
        ++it;
    }
    reindexVisible();
    Q_EMIT countChanged();
    threadsMoved();
}

void MessageModel::updateRow(const QString &key, const std::function<void(MessageRow &)> &change)
{
    const int i = m_index.value(key, -1);
    if (i < 0) {
        return;
    }
    change(m_all[i]);
    const int shown = indexOf(key);
    if (shown >= 0) {
        Q_EMIT dataChanged(index(shown), index(shown));
    }
    // The conversation's row shows it too, read or flagged.
    if (const ThreadInfo *t = threadOf(i); t && t->head >= 0 && t->head != i) {
        if (const int h = m_shownAt.value(t->head, -1); h >= 0) {
            Q_EMIT dataChanged(index(h), index(h));
        }
    }
}

void MessageModel::setSelection(const QStringList &keys)
{
    const QSet<QString> now(keys.cbegin(), keys.cend());
    if (now == m_selected) {
        return;
    }
    QList<int> changed;
    for (const QString &k : std::as_const(m_selected)) {
        if (!now.contains(k)) {
            if (const int j = indexOf(k); j >= 0) {
                changed.append(j);
            }
        }
    }
    for (const QString &k : now) {
        if (!m_selected.contains(k)) {
            if (const int j = indexOf(k); j >= 0) {
                changed.append(j);
            }
        }
    }
    m_selected = now;
    if (changed.isEmpty()) {
        return;
    }
    // One signal for the whole span: after Select all in a big folder, a
    // signal for each row cost more than redrawing the few on screen.
    const auto [low, high] = std::minmax_element(changed.cbegin(), changed.cend());
    Q_EMIT dataChanged(index(*low), index(*high), {SelectedRole});
}

QDateTime MessageModel::nextSnoozeEnd() const
{
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime next;
    for (const MessageRow &r : m_all) {
        if (r.snoozedUntil.isValid() && r.snoozedUntil > now && (!next.isValid() || r.snoozedUntil < next)) {
            next = r.snoozedUntil;
        }
    }
    return next;
}

const MessageRow *MessageModel::row(const QString &key) const
{
    const int i = m_index.value(key, -1);
    return i < 0 ? nullptr : &m_all.at(i);
}

const MessageRow *MessageModel::rowAt(int i) const
{
    if (i < 0 || i >= m_visible.size()) {
        return nullptr;
    }
    return &m_all.at(m_visible.at(i));
}

int MessageModel::indexOf(const QString &key) const
{
    const int at = m_index.value(key, -1);
    if (at < 0) {
        return -1;
    }
    const int shown = m_shownAt.value(at, -1);
    if (shown >= 0 && shown < m_visible.size() && m_visible.at(shown) == at) {
        return shown;
    }
    // Asked for while rows are being added or taken away, before the index
    // of shown rows is rebuilt.
    for (int i = 0; i < m_visible.size(); ++i) {
        if (m_visible.at(i) == at) {
            return i;
        }
    }
    return -1;
}

QString MessageModel::keyAt(int i) const
{
    if (i < 0 || i >= m_visible.size()) {
        return {};
    }
    return m_keys.at(m_visible.at(i));
}

QString MessageModel::neighbour(const QString &key, bool previousFirst) const
{
    const int i = indexOf(key);
    if (i < 0) {
        return {};
    }
    if (previousFirst && i > 0) {
        return keyAt(i - 1);
    }
    if (i + 1 < m_visible.size()) {
        return keyAt(i + 1);
    }
    return i > 0 ? keyAt(i - 1) : QString();
}

void MessageModel::applyFilter()
{
    m_visible = filterRows(m_all, &m_threads);
    reindexVisible();
    threadsMoved();
}

QList<int> MessageModel::filterRows(const QList<MessageRow> &rows, Threads *threads) const
{
    QList<int> visible;
    visible.reserve(rows.size());
    threads->clear();
    const QDateTime now = QDateTime::currentDateTime();
    const bool category = m_filter.startsWith(QLatin1String("category:"));
    const QString keyword = category ? keywordFor(m_filter.mid(9)) : QString();
    const auto snoozed = [&now](const MessageRow &r) {
        return r.snoozedUntil.isValid() && r.snoozedUntil > now;
    };
    // Focused or Other picks a conversation by the message its row shows.
    const auto passes = [&](const MessageRow &r) {
        if (pivot && !pivot(r)) {
            return false;
        }
        if ((m_filter == QLatin1String("unread") && !r.unread) || (m_filter == QLatin1String("flagged") && !r.flagged)
            || (m_filter == QLatin1String("attachments") && !r.attachment)) {
            return false;
        }
        return !category || r.keywords.contains(keyword);
    };
    if (!m_conversations) {
        for (int i = 0; i < rows.size(); ++i) {
            const MessageRow &r = rows.at(i);
            if (!r.companion && !snoozed(r) && passes(r)) {
                visible.append(i);
            }
        }
        return visible;
    }
    // Every message of each conversation, whatever the filter, so acting on
    // its row acts on all of it.
    for (int i = 0; i < rows.size(); ++i) {
        const MessageRow &r = rows.at(i);
        if (r.thread != 0 && !snoozed(r)) {
            (*threads)[r.thread].members.append(i);
        }
    }
    for (ThreadInfo &t : *threads) {
        if (t.members.size() > 1) {
            std::stable_sort(t.members.begin(), t.members.end(), [&rows](int a, int b) {
                return rows.at(a).date > rows.at(b).date;
            });
        }
    }
    // rows are in the list's order, so the first of a conversation that
    // passes the filter is the one its row shows. An opened conversation
    // lists the rest of it under the row, newest first, as Outlook does.
    for (int i = 0; i < rows.size(); ++i) {
        const MessageRow &r = rows.at(i);
        if (r.companion || snoozed(r) || !passes(r)) {
            continue;
        }
        if (r.thread == 0) {
            visible.append(i);
            continue;
        }
        ThreadInfo &t = (*threads)[r.thread];
        if (t.head >= 0) {
            continue;
        }
        t.head = i;
        visible.append(i);
        if (t.members.size() > 1 && m_open.contains(r.thread)) {
            for (int m : std::as_const(t.members)) {
                if (m != i) {
                    visible.append(m);
                }
            }
        }
    }
    return visible;
}

int MessageModel::colourOf(const QString &address)
{
    quint32 h = 2166136261u;
    for (const QChar c : address.toLower()) {
        h = (h ^ c.unicode()) * 16777619u;
    }
    return int(h % 8);
}

QString MessageModel::initials(const QString &name)
{
    QString clean = name;
    clean.remove(QLatin1Char('"'));
    const int at = clean.indexOf(QLatin1Char('@'));
    if (at > 0) {
        clean = clean.left(at).replace(QLatin1Char('.'), QLatin1Char(' '));
    }
    const QStringList words = clean.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString out;
    for (const QString &w : words) {
        if (w.at(0).isLetterOrNumber()) {
            out += w.at(0).toUpper();
        }
        if (out.size() == 2) {
            break;
        }
    }
    if (out.isEmpty() && !clean.isEmpty()) {
        out = clean.left(1).toUpper();
    }
    return out;
}

QString MessageModel::timeLabel(const QDateTime &date)
{
    const QDate today = QDate::currentDate();
    const QDate d = date.date();
    if (d == today) {
        return Formats::time(date);
    }
    if (d == today.addDays(-1)) {
        return tr("Yesterday");
    }
    if (d > today.addDays(-7)) {
        return Formats::names().dayName(d.dayOfWeek(), QLocale::ShortFormat);
    }
    return Formats::shortDate(d);
}

QString MessageModel::sectionOf(const QDateTime &date, bool pinned)
{
    if (pinned) {
        return tr("Pinned");
    }
    const QDate today = QDate::currentDate();
    const QDate d = date.date();
    if (d == today) {
        return tr("Today");
    }
    if (d == today.addDays(-1)) {
        return tr("Yesterday");
    }
    // The last seven days, as the design groups Saturday and Friday under
    // "This week" on a Monday.
    if (d > today.addDays(-7)) {
        return tr("This week");
    }
    if (d > today.addDays(-14)) {
        return tr("Last week");
    }
    if (d.year() == today.year()) {
        return Formats::names().standaloneMonthName(d.month());
    }
    return QString::number(d.year());
}
