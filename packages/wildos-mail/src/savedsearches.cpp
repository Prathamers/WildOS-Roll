#include "savedsearches.h"

#include "mailengine.h"
#include "searchindex.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace
{
const QChar keySep = QLatin1Char('\x1f');

QString searchesPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/searches.json");
}

// What stays as chosen from one search to the next.
QVariantMap placesOnly(const QVariantMap &options)
{
    QVariantMap out;
    for (const char *name : {"scope", "includeDeleted", "server"}) {
        if (const QVariant value = options.value(QLatin1String(name)); value.isValid()) {
            out.insert(QLatin1String(name), value);
        }
    }
    return out;
}
}

const QString SavedSearches::group = QStringLiteral(":searches");

QString SavedSearch::title() const
{
    if (!name.isEmpty()) {
        return name;
    }
    return ready == QLatin1String("unread") ? MailEngine::tr("Unread mail")
        : ready == QLatin1String("flagged") ? MailEngine::tr("Flagged")
                                            : MailEngine::tr("With attachments");
}

void SavedSearches::load()
{
    QFile file(searchesPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = v.toObject();
        const SavedSearch s{o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("name")).toString(),
                            o.value(QStringLiteral("ready")).toString(), o.value(QStringLiteral("text")).toString(),
                            o.value(QStringLiteral("options")).toObject().toVariantMap()};
        if (!s.id.isEmpty() && !find(s.id)) {
            m_list.append(s);
        }
    }
}

void SavedSearches::save() const
{
    QJsonArray list;
    for (const SavedSearch &s : m_list) {
        list.append(QJsonObject{{QStringLiteral("id"), s.id},
                                {QStringLiteral("name"), s.name},
                                {QStringLiteral("ready"), s.ready},
                                {QStringLiteral("text"), s.text},
                                {QStringLiteral("options"), QJsonObject::fromVariantMap(s.options)}});
    }
    QDir().mkpath(QFileInfo(searchesPath()).absolutePath());
    QSaveFile file(searchesPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson());
        file.commit();
    }
}

const SavedSearch *SavedSearches::find(const QString &id) const
{
    const auto it = std::find_if(m_list.cbegin(), m_list.cend(), [&id](const SavedSearch &s) {
        return s.id == id;
    });
    return it == m_list.cend() ? nullptr : &*it;
}

bool SavedSearches::haveWords() const
{
    return std::any_of(m_list.cbegin(), m_list.cend(), [](const SavedSearch &s) {
        return !s.text.isEmpty();
    });
}

void SavedSearches::add(const SavedSearch &search)
{
    m_list.append(search);
    save();
}

void SavedSearches::rename(const QString &id, const QString &name)
{
    for (SavedSearch &s : m_list) {
        if (s.id == id) {
            s.name = name;
            save();
        }
    }
}

void SavedSearches::remove(const QString &id)
{
    m_list.removeIf([&id](const SavedSearch &s) {
        return s.id == id;
    });
    save();
}

void SavedSearches::move(const QString &id, int to)
{
    for (int i = 0; i < m_list.size(); ++i) {
        if (m_list.at(i).id == id) {
            m_list.move(i, qBound(0, to, int(m_list.size()) - 1));
            save();
            return;
        }
    }
}

void SavedSearches::removeAccount(const QString &accountId)
{
    const auto gone = m_list.removeIf([&accountId](const SavedSearch &s) {
        return s.options.value(QStringLiteral("folder")).toString().startsWith(accountId + keySep);
    });
    if (gone > 0) {
        save();
    }
}

void SavedSearches::folderRenamed(const QString &accountId, const QString &from, const QString &to, const QString &label)
{
    bool changed = false;
    const QString was = accountId + keySep + from;
    for (SavedSearch &s : m_list) {
        const QString folder = s.options.value(QStringLiteral("folder")).toString();
        if (folder == was) {
            s.options.insert(QStringLiteral("folder"), accountId + keySep + to);
            s.options.insert(QStringLiteral("folderName"), label);
            changed = true;
        } else if (folder.startsWith(was + QLatin1Char('/'))) {
            s.options.insert(QStringLiteral("folder"), accountId + keySep + to + folder.mid(was.size()));
            changed = true;
        }
    }
    if (changed) {
        save();
    }
}

// Saved searches in the engine.

QVariantList MailEngine::savedSearches() const
{
    QVariantList out;
    for (const SavedSearch &s : m_saved.all()) {
        out.append(QVariantMap{{QStringLiteral("id"), s.id}, {QStringLiteral("name"), s.title()}, {QStringLiteral("ready"), s.ready}});
    }
    return out;
}

bool MailEngine::searchIsSaved() const
{
    const SavedSearch *s = m_saved.find(m_savedSearch);
    return s && s->text == m_searchText && s->options == m_searchOptions;
}

void MailEngine::saveSearch(const QString &name)
{
    const QString clean = name.simplified();
    if (!searching() || clean.isEmpty()) {
        return;
    }
    SavedSearch s;
    s.id = AccountStore::newId();
    s.name = clean;
    s.text = m_searchText;
    s.options = m_searchOptions;
    // "Current folder" becomes the folder it is now.
    if (s.options.value(QStringLiteral("scope")).toString() == QLatin1String("current")) {
        s.options.remove(QStringLiteral("scope"));
        if (!s.options.contains(QStringLiteral("folder"))) {
            if (m_folderAccount.isEmpty()) {
                s.options.insert(QStringLiteral("scope"), m_folderRole);
            } else {
                s.options.insert(QStringLiteral("folder"), m_folderAccount + keySep + m_folderFullName);
                s.options.insert(QStringLiteral("folderName"), folderLabel(m_folderAccount, m_folderFullName));
            }
        }
    }
    m_saved.add(s);
    if (m_savedSearch.isEmpty()) {
        m_optionsBefore = placesOnly(m_searchOptions);
    }
    m_savedSearch = s.id;
    m_searchOptions = s.options;
    Q_EMIT searchChanged();
    Q_EMIT folderChanged();
    savedMoved();
}

void MailEngine::addReadySearch(const QString &ready)
{
    const auto &all = m_saved.all();
    if (std::any_of(all.cbegin(), all.cend(), [&ready](const SavedSearch &s) {
            return s.ready == ready;
        })) {
        return;
    }
    if (ready == QLatin1String("unread") || ready == QLatin1String("flagged") || ready == QLatin1String("attachments")) {
        m_saved.add({AccountStore::newId(), {}, ready, {}, {{ready, true}}});
        savedMoved();
    }
}

void MailEngine::savedMoved()
{
    rebuildFolderModel();
    Q_EMIT savedSearchesChanged();
    if (m_countSaved) {
        m_savedTimer.start(200);
    }
}

void MailEngine::openSavedSearch(const QString &id)
{
    const SavedSearch *found = m_saved.find(id);
    if (!found) {
        return;
    }
    const SavedSearch s = *found;
    if (m_savedSearch.isEmpty()) {
        m_optionsBefore = placesOnly(m_searchOptions);
    }
    m_savedSearch = id;
    m_searchOptions = s.options;
    m_searchShown = false;
    Q_EMIT searchWordsChanged(s.text);
    startSearch(s.text);
}

void MailEngine::leaveSavedSearch()
{
    if (m_savedSearch.isEmpty()) {
        return;
    }
    m_savedSearch.clear();
    m_searchOptions = m_optionsBefore;
    m_searchAgain.stop();
    Q_EMIT searchWordsChanged({});
}

void MailEngine::renameSavedSearch(const QString &id, const QString &name)
{
    const QString clean = name.simplified();
    if (clean.isEmpty()) {
        return;
    }
    m_saved.rename(id, clean);
    savedMoved();
    if (id == m_savedSearch) {
        Q_EMIT folderChanged();
    }
}

void MailEngine::removeSavedSearch(const QString &id)
{
    m_saved.remove(id);
    m_savedUnread.remove(id);
    if (id == m_savedSearch) {
        clearSearch();
    }
    savedMoved();
}

void MailEngine::moveSavedSearch(const QString &id, int to)
{
    m_saved.move(id, to);
    savedMoved();
}

void MailEngine::savedSearchesMayChange(const QString &accountId, const QString &full)
{
    // Started once and left to run, so a long sync still shows as it goes.
    if (!m_savedSearch.isEmpty() && !m_searchAgain.isActive()) {
        m_searchAgain.start();
    }
    if (m_countSaved && !m_saved.all().isEmpty()) {
        m_savedStale.insert(accountId + keySep + full);
        if (!m_savedTimer.isActive()) {
            m_savedTimer.start(1500);
        }
    }
    // The words of a new message reach the search index after the message
    // itself, so searches with words look again when they have.
    if ((!m_savedSearch.isEmpty() || m_countSaved) && m_saved.haveWords()) {
        m_savedLate.insert(accountId + keySep + full);
        if (!m_lateTimer.isActive()) {
            m_lateTimer.start();
        }
    }
}

void MailEngine::searchedAgain(int generation, QList<MessageRow> rows)
{
    if (generation != m_generation || m_savedSearch.isEmpty()) {
        return;
    }
    rows.removeIf([this](const MessageRow &r) {
        return m_pendingGone.contains(r.key());
    });
    QSet<QString> found;
    for (const MessageRow &r : std::as_const(rows)) {
        found.insert(r.key());
    }
    // What only the server found stays, and so does what is being read
    // though it no longer fits ("Unread mail"), until the selection moves.
    m_searchKept = false;
    for (const MessageRow &r : std::as_const(m_searchRows)) {
        const QString key = r.key();
        if (found.contains(key)) {
            continue;
        }
        if (m_serverKeys.contains(key)) {
            rows.append(r);
        } else if (m_selection.contains(key)) {
            rows.append(r);
            m_searchKept = true;
        }
    }
    m_searchFresh = true;
    addSearchRows(generation, rows);
}

void MailEngine::countSavedSearches()
{
    if (!m_countSaved) {
        m_countSaved = true;
        // Counting opens every folder, so it lets Mail start first.
        m_savedTimer.start(5000);
    }
}

void MailEngine::countSaved()
{
    if (m_saved.all().isEmpty()) {
        return;
    }
    if (m_countingSaved) {
        m_savedTimer.start(1500);
        return;
    }
    // "This week" and the like mean other days now.
    if (const QDate today = QDate::currentDate(); today != m_savedDay) {
        m_savedDay = today;
        m_savedUnread.clear();
    }
    struct Job {
        QString id;
        QString text;
        QByteArray unread;
        QByteArray named;
        QList<QPair<QString, QString>> folders;
    };
    QList<Job> jobs;
    const QSet<QString> stale = std::exchange(m_savedStale, {});
    for (const SavedSearch &s : m_saved.all()) {
        Job job{s.id, s.text, unreadExpression({}, s.options), s.text.isEmpty() ? QByteArray() : unreadExpression(s.text, s.options), {}};
        QHash<QString, QSet<quint64>> &counted = m_savedUnread[s.id];
        QSet<QString> looked;
        for (const auto &folder : searchFolderList(s.options)) {
            const QString fk = folder.first + keySep + folder.second;
            looked.insert(fk);
            if (!counted.contains(fk) || stale.contains(fk)) {
                job.folders.append(folder);
            }
        }
        counted.removeIf([&looked](const auto &it) {
            return !looked.contains(it.key());
        });
        if (!job.folders.isEmpty()) {
            jobs.append(job);
        }
    }
    if (jobs.isEmpty()) {
        return;
    }
    m_countingSaved = true;
    QPointer<MailEngine> self(this);
    m_savedPool.start([this, self, jobs]() {
        QHash<QString, QHash<QString, QSet<quint64>>> result;
        for (const Job &job : jobs) {
            const QByteArray fts = job.text.isEmpty() ? QByteArray() : SearchIndex::ftsQuery(job.text);
            for (const auto &[accountId, full] : job.folders) {
                QSet<quint64> &ids = result[job.id][accountId + keySep + full];
                CamelFolder *folder = folderSync(accountId, full, nullptr);
                if (!folder) {
                    continue;
                }
                // The same message under several Gmail labels counts once.
                const quint64 salt = qHash(accountId, 0);
                const auto note = [&](const char *uid, quint64 stored) {
                    CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid);
                    if (!mi) {
                        return;
                    }
                    const quint64 id = camel_message_info_get_message_id(mi);
                    if (!(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED) && (stored == 0 || id == 0 || stored == id)) {
                        ids.insert(id != 0 ? id ^ salt : quint64(qHash(accountId + keySep + full + keySep + QString::fromUtf8(uid), 0)));
                    }
                    g_object_unref(mi);
                };
                const auto each = [folder](const QByteArray &expression, const auto &take) {
                    if (GPtrArray *uids = camel_folder_search_by_expression(folder, expression.constData(), nullptr, nullptr)) {
                        for (guint i = 0; i < uids->len; ++i) {
                            take(static_cast<const char *>(uids->pdata[i]));
                        }
                        camel_folder_search_free(folder, uids);
                    }
                };
                if (job.text.isEmpty()) {
                    each(job.unread, [&note](const char *uid) {
                        note(uid, 0);
                    });
                    continue;
                }
                each(job.named, [&note](const char *uid) {
                    note(uid, 0);
                });
                QSet<QString> unread;
                each(job.unread, [&unread](const char *uid) {
                    unread.insert(QString::fromUtf8(uid));
                });
                if (unread.isEmpty()) {
                    continue;
                }
                for (const SearchIndex::Hit &hit : SearchIndex::instance().match(accountId, full, fts)) {
                    if (unread.contains(hit.uid)) {
                        note(hit.uid.toUtf8().constData(), hit.messageId);
                    }
                }
            }
        }
        if (!self) {
            return;
        }
        QMetaObject::invokeMethod(self, [this, result]() {
            m_countingSaved = false;
            for (auto it = result.cbegin(); it != result.cend(); ++it) {
                if (!m_saved.find(it.key())) {
                    continue;
                }
                for (auto f = it->cbegin(); f != it->cend(); ++f) {
                    m_savedUnread[it.key()].insert(f.key(), f.value());
                }
            }
            m_countsTimer.start();
        }, Qt::QueuedConnection);
    });
}
