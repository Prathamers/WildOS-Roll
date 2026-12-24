#include "mailengine.h"
#include "mailnetwork.h"
#include "regionlocale.h"
#include "peopleengine.h"
#include "calendarengine.h"
#include "formats.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QProcess>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QStringDecoder>
#include <QPointer>
#include <QGuiApplication>
#include <QDBusConnection>
#include <fcntl.h>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextDocumentFragment>
#include <QTimeZone>
#include "composer.h"
#include "microsoftsignin.h"
#include "threads.h"
#include <QSaveFile>
#include <QSslSocket>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFileInfo>
#include <QDir>
#include <QJSEngine>
#include <QLoggingCategory>
#include <QFile>
#include <QNetworkInformation>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QUuid>

#include <algorithm>

#include "camelsession.h"
#include "connectioncheck.h"
#include "focused.h"
#include "mailaddress.h"
#include "searchindex.h"
#include "workoffline.h"

#include <gio/gio.h>

#include <pwd.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(mailLog, "wildos.mail", QtInfoMsg)

namespace
{
const QChar keySep = QLatin1Char('\x1f');

QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

CamelNetworkSecurityMethod securityOf(const QString &security)
{
    if (security == QLatin1String("ssl")) {
        return CAMEL_NETWORK_SECURITY_METHOD_SSL_ON_ALTERNATE_PORT;
    }
    if (security == QLatin1String("starttls")) {
        return CAMEL_NETWORK_SECURITY_METHOD_STARTTLS_ON_STANDARD_PORT;
    }
    return CAMEL_NETWORK_SECURITY_METHOD_NONE;
}

// The folder's job, from the server's special-use flags or, for servers
// that don't send them, from its name.
QString roleOf(const CamelFolderInfo *fi, const QString &provider)
{
    switch (fi->flags & CAMEL_FOLDER_TYPE_MASK) {
    case CAMEL_FOLDER_TYPE_INBOX:
        return QStringLiteral("inbox");
    case CAMEL_FOLDER_TYPE_SENT:
        return QStringLiteral("sent");
    case CAMEL_FOLDER_TYPE_DRAFTS:
        return QStringLiteral("drafts");
    case CAMEL_FOLDER_TYPE_TRASH:
        return QStringLiteral("trash");
    case CAMEL_FOLDER_TYPE_JUNK:
        return QStringLiteral("junk");
    case CAMEL_FOLDER_TYPE_ARCHIVE:
        return QStringLiteral("archive");
    case CAMEL_FOLDER_TYPE_ALL:
        // Gmail archives by taking the Inbox label off, which leaves the
        // message in All Mail.
        return provider == QLatin1String("gmail") ? QStringLiteral("archive") : QStringLiteral("all");
    default:
        break;
    }
    const QString name = str(fi->display_name).toLower();
    const QString full = str(fi->full_name).toLower();
    if (full == QLatin1String("inbox")) {
        return QStringLiteral("inbox");
    }
    if (name == QLatin1String("sent") || name == QLatin1String("sent items") || name == QLatin1String("sent messages") || name == QLatin1String("sent mail")) {
        return QStringLiteral("sent");
    }
    if (name == QLatin1String("drafts") || name == QLatin1String("draft")) {
        return QStringLiteral("drafts");
    }
    if (name == QLatin1String("trash") || name == QLatin1String("deleted items") || name == QLatin1String("deleted messages") || name == QLatin1String("bin")) {
        return QStringLiteral("trash");
    }
    if (name == QLatin1String("junk") || name == QLatin1String("spam") || name == QLatin1String("junk e-mail") || name == QLatin1String("junk email") || name == QLatin1String("bulk mail")) {
        return QStringLiteral("junk");
    }
    if (name == QLatin1String("archive") || name == QLatin1String("archives")) {
        return QStringLiteral("archive");
    }
    return QStringLiteral("folder");
}

QString roleName(const QString &role)
{
    if (role == QLatin1String("inbox")) {
        return MailEngine::tr("Inbox");
    }
    if (role == QLatin1String("sent")) {
        return MailEngine::tr("Sent items");
    }
    if (role == QLatin1String("drafts")) {
        return MailEngine::tr("Drafts");
    }
    if (role == QLatin1String("trash")) {
        return MailEngine::tr("Deleted items");
    }
    if (role == QLatin1String("junk")) {
        return MailEngine::tr("Junk email");
    }
    if (role == QLatin1String("archive")) {
        return MailEngine::tr("Archive");
    }
    if (role == QLatin1String("outbox")) {
        return MailEngine::tr("Outbox");
    }
    return {};
}

int roleOrder(const QString &role)
{
    static const QStringList order = {QStringLiteral("inbox"), QStringLiteral("drafts"), QStringLiteral("outbox"), QStringLiteral("sent"),
                                      QStringLiteral("archive"), QStringLiteral("trash"), QStringLiteral("junk")};
    const int i = order.indexOf(role);
    return i < 0 ? order.size() : i;
}

void parseAddress(const gchar *raw, QString *name, QString *address)
{
    name->clear();
    address->clear();
    if (!raw || !*raw) {
        return;
    }
    CamelInternetAddress *addr = camel_internet_address_new();
    if (camel_address_decode(CAMEL_ADDRESS(addr), raw) > 0) {
        const gchar *n = nullptr;
        const gchar *a = nullptr;
        camel_internet_address_get(addr, 0, &n, &a);
        *name = str(n);
        *address = str(a);
    }
    g_object_unref(addr);
    if (name->isEmpty()) {
        *name = address->isEmpty() ? str(raw) : *address;
    }
}

QString firstNames(const gchar *raw)
{
    if (!raw || !*raw) {
        return {};
    }
    CamelInternetAddress *addr = camel_internet_address_new();
    QStringList names;
    if (camel_address_decode(CAMEL_ADDRESS(addr), raw) > 0) {
        for (int i = 0; i < camel_address_length(CAMEL_ADDRESS(addr)); ++i) {
            const gchar *n = nullptr;
            const gchar *a = nullptr;
            camel_internet_address_get(addr, i, &n, &a);
            names << (n && *n ? str(n) : str(a));
        }
    }
    g_object_unref(addr);
    return names.join(QStringLiteral(", "));
}

// Everyone a message is from or to, as hashes of their addresses, for
// telling one conversation from another with the same subject.
void addPeople(const gchar *raw, QList<uint> *out)
{
    if (!raw || !*raw) {
        return;
    }
    CamelInternetAddress *addr = camel_internet_address_new();
    if (camel_address_decode(CAMEL_ADDRESS(addr), raw) > 0) {
        for (int i = 0; i < camel_address_length(CAMEL_ADDRESS(addr)); ++i) {
            const gchar *n = nullptr;
            const gchar *a = nullptr;
            if (camel_internet_address_get(addr, i, &n, &a) && a && *a) {
                out->append(uint(qHash(QString::fromUtf8(a).toLower())));
            }
        }
    }
    g_object_unref(addr);
}

QString outboxDir(const QString &accountId)
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/outbox/") + accountId;
}

MessageRow rowFrom(const QString &accountId, const QString &folder, CamelMessageInfo *mi)
{
    MessageRow r;
    r.accountId = accountId;
    r.folder = folder;
    r.uid = str(camel_message_info_get_uid(mi));
    parseAddress(camel_message_info_get_from(mi), &r.fromName, &r.fromAddress);
    r.to = firstNames(camel_message_info_get_to(mi));
    QString toName;
    parseAddress(camel_message_info_get_to(mi), &toName, &r.toAddress);
    r.subject = str(camel_message_info_get_subject(mi));
    r.preview = str(camel_message_info_get_preview(mi)).simplified();
    gint64 when = camel_message_info_get_date_received(mi);
    if (when <= 0) {
        when = camel_message_info_get_date_sent(mi);
    }
    r.date = QDateTime::fromSecsSinceEpoch(when);
    const guint32 flags = camel_message_info_get_flags(mi);
    r.unread = !(flags & CAMEL_MESSAGE_SEEN);
    r.flagged = flags & CAMEL_MESSAGE_FLAGGED;
    r.attachment = flags & CAMEL_MESSAGE_ATTACHMENTS;
    r.draft = flags & CAMEL_MESSAGE_DRAFT;
    r.list = camel_message_info_get_mlist(mi) && *camel_message_info_get_mlist(mi);
    r.bulk = FocusedInbox::bulk(mi);
    r.pinned = camel_message_info_get_user_flag(mi, "wildos-pinned");
    r.size = camel_message_info_get_size(mi);
    r.messageId = camel_message_info_get_message_id(mi);
    // Camel keeps In-Reply-To with the References.
    if (const GArray *refs = camel_message_info_get_references(mi)) {
        r.references.reserve(refs->len);
        for (guint i = 0; i < refs->len; ++i) {
            r.references.append(g_array_index(refs, guint64, i));
        }
    }
    r.topic = MessageModel::topic(r.subject);
    r.reply = r.topic != r.subject.simplified().toLower();
    addPeople(camel_message_info_get_from(mi), &r.people);
    addPeople(camel_message_info_get_to(mi), &r.people);
    addPeople(camel_message_info_get_cc(mi), &r.people);
    if (const CamelNamedFlags *keywords = camel_message_info_get_user_flags(mi)) {
        for (guint i = 0; i < camel_named_flags_get_length(keywords); ++i) {
            r.keywords.append(str(camel_named_flags_get(keywords, i)));
        }
    }
    if (const gchar *snooze = camel_message_info_get_user_tag(mi, "wildos-snooze")) {
        r.snoozedUntil = QDateTime::fromString(str(snooze), Qt::ISODate);
    }
    if (const gchar *due = camel_message_info_get_user_tag(mi, "due-by")) {
        r.due = QDateTime::fromString(str(due), Qt::ISODate);
    }
    return r;
}

const char *trackerDayKey(const QDate &d)
{
    static thread_local QByteArray key;
    key = "trackers/" + d.toString(Qt::ISODate).toLatin1();
    return key.constData();
}
}

// What went wrong, in words the person can act on. What the server or Camel
// said goes to the log and not the screen: it is English, technical and can
// carry server names and addresses. `otherwise` is the sentence for a reason
// that isn't one of the common ones.
QString MailEngine::plainError(const GError *error, const QString &otherwise)
{
    if (!error) {
        return otherwise;
    }
    qCWarning(mailLog) << g_quark_to_string(error->domain) << error->code << error->message;
    const QString text = QString::fromUtf8(error->message).toLower();
    const auto says = [&text](const char *words) {
        return text.contains(QLatin1String(words));
    };
    const auto io = [error](int code) {
        return g_error_matches(error, G_IO_ERROR, code);
    };
    if (g_error_matches(error, CAMEL_SERVICE_ERROR, CAMEL_SERVICE_ERROR_CANT_AUTHENTICATE) || says("authenticationfailed") || says("invalid credentials")) {
        return tr("Your email provider didn't accept the password. Sign in again.");
    }
    if (says("alreadyexists") || says("already exists")) {
        return tr("There is already a folder with that name.");
    }
    if (says("overquota") || says("quota")) {
        return tr("Your mailbox is full. Delete some mail to make room.");
    }
    if (says("nonexistent") || g_error_matches(error, CAMEL_STORE_ERROR, CAMEL_STORE_ERROR_NO_FOLDER)) {
        return tr("That folder isn't there any more.");
    }
    if (says("noperm") || io(G_IO_ERROR_PERMISSION_DENIED) || g_error_matches(error, CAMEL_FOLDER_ERROR, CAMEL_FOLDER_ERROR_INSUFFICIENT_PERMISSION)) {
        return tr("Your email provider doesn't allow that.");
    }
    if (io(G_IO_ERROR_NO_SPACE)) {
        return tr("This PC has run out of space.");
    }
    if (io(G_IO_ERROR_TIMED_OUT)) {
        return tr("Your email provider took too long to answer. Try again in a moment.");
    }
    if (error->domain == G_TLS_ERROR) {
        return tr("Couldn't make a secure connection to your email provider.");
    }
    if (error->domain == G_RESOLVER_ERROR || io(G_IO_ERROR_HOST_NOT_FOUND)) {
        return tr("Couldn't find your email provider's server. Check that this PC is online.");
    }
    if (io(G_IO_ERROR_HOST_UNREACHABLE) || io(G_IO_ERROR_NETWORK_UNREACHABLE) || io(G_IO_ERROR_CONNECTION_REFUSED) || io(G_IO_ERROR_NOT_CONNECTED)
        || io(G_IO_ERROR_CONNECTION_CLOSED) || g_error_matches(error, CAMEL_SERVICE_ERROR, CAMEL_SERVICE_ERROR_UNAVAILABLE)
        || g_error_matches(error, CAMEL_SERVICE_ERROR, CAMEL_SERVICE_ERROR_NOT_CONNECTED)) {
        return tr("Couldn't reach your email provider. Check that this PC is online.");
    }
    return otherwise;
}

namespace
{
ConnectionCheck::Server incomingOf(const Account &account)
{
    return {account.imapHost, account.imapPort, account.imapSecurity, false};
}

ConnectionCheck::Server outgoingOf(const Account &account)
{
    return {account.smtpHost, account.smtpPort, account.smtpSecurity, true};
}

// What went wrong with a server, naming it and its port where trying it
// again shows why. For a worker thread.
QString serverError(const ConnectionCheck::Server &server, const GError *error, const QString &otherwise)
{
    const QString plain = MailEngine::plainError(error, otherwise);
    const QString why = ConnectionCheck::describe(ConnectionCheck::probe(server), server);
    return why.isEmpty() ? plain : why;
}
}

MailEngine *MailEngine::instance()
{
    static MailEngine *engine = new MailEngine();
    return engine;
}

MailEngine *MailEngine::create(QQmlEngine *, QJSEngine *)
{
    MailEngine *engine = instance();
    QJSEngine::setObjectOwnership(engine, QJSEngine::CppOwnership);
    return engine;
}

MailEngine::MailEngine(QObject *parent)
    : QObject(parent)
    , m_folderModel(new FolderModel(this))
    , m_messageModel(new MessageModel(this))
{
    m_syncHold.setSingleShot(true);
    m_syncHold.setInterval(700);
    connect(&m_syncHold, &QTimer::timeout, this, &MailEngine::syncingChanged);
    Session::instance();
    // Microsoft's rotated refresh token goes to the password store in place
    // of the old one, which stops working 90 days after it was issued.
    QPointer<MailEngine> self(this);
    Session::instance().setRefreshSaver([self](const QString &id, const QString &refreshToken) {
        if (id.startsWith(QLatin1String("test-"))) {
            return;
        }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, id, refreshToken]() {
            if (self && self->m_store.find(id)) {
                self->m_store.writePassword(id, refreshToken);
            }
        }, Qt::QueuedConnection);
    });
    const QVariantMap expanded = QSettings().value(QStringLiteral("mail/expanded")).toMap();
    for (auto it = expanded.cbegin(); it != expanded.cend(); ++it) {
        m_expanded.insert(it.key(), it.value().toBool());
    }
    const QStringList closed = QSettings().value(QStringLiteral("mail/closedFolders")).toStringList();
    m_closedFolders = QSet<QString>(closed.cbegin(), closed.cend());
    loadRules();
    loadJunkLists();
    loadSignatures();
    m_muted.load();
    m_messageModel->muted = [this](const MessageRow &r) {
        return m_muted.find(r.accountId, r.messageId, r.references) != nullptr;
    };
    m_saved.load();
    m_searchAgain.setSingleShot(true);
    m_searchAgain.setInterval(700);
    connect(&m_searchAgain, &QTimer::timeout, this, [this]() {
        if (m_savedSearch.isEmpty()) {
            return;
        }
        if (m_searchPasses > 0 || m_searchingAgain) {
            m_searchAgain.start();
        } else {
            runSearch(true);
        }
    });
    m_savedTimer.setSingleShot(true);
    m_lateTimer.setSingleShot(true);
    m_lateTimer.setInterval(20000);
    connect(&m_lateTimer, &QTimer::timeout, this, [this]() {
        m_savedStale.unite(std::exchange(m_savedLate, {}));
        if (m_countSaved) {
            m_savedTimer.start(0);
        }
        if (!m_savedSearch.isEmpty()) {
            m_searchAgain.start();
        }
    });
    m_savedPool.setMaxThreadCount(1);
    m_savedPool.setThreadPriority(QThread::LowPriority);
    connect(&m_savedTimer, &QTimer::timeout, this, &MailEngine::countSaved);
    m_messageModel->folderName = [this](const QString &accountId, const QString &folder) {
        return folderLabel(accountId, folder);
    };
    // Turning conversations on brings in Sent, whose replies belong in them.
    connect(m_messageModel, &MessageModel::conversationsChanged, this, [this]() {
        if (searching()) {
            return;
        }
        for (const auto &[accountId, full] : companionFolders()) {
            if (!m_folderRows.contains(accountId + keySep + full)) {
                readFolder(accountId, full, m_generation);
            }
        }
        showFolderRows();
    });

    // A transfer's counts come from its worker; the page reads them a few
    // times a second rather than being told of every message.
    m_transferTick.setInterval(250);
    connect(&m_transferTick, &QTimer::timeout, this, &MailEngine::transferChanged);

    // Reading the mail kept on this PC takes a few workers at most; the
    // shared pool stays free for the servers.
    m_localPool.setMaxThreadCount(3);
    // Once the accounts have listed their folders, the search index
    // catches up with mail kept before it last ran.
    SearchIndex::instance().backfill(this, 30000);
    FocusedInbox::instance()->attach(this);

    m_outboxTimer.setSingleShot(true);
    connect(&m_outboxTimer, &QTimer::timeout, this, &MailEngine::sendOutbox);
    QTimer::singleShot(0, this, &MailEngine::scheduleOutbox);

    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(250);
    connect(&m_reloadTimer, &QTimer::timeout, this, &MailEngine::applyFolderChanges);
    m_countsTimer.setSingleShot(true);
    m_countsTimer.setInterval(100);
    connect(&m_countsTimer, &QTimer::timeout, this, &MailEngine::rebuildFolderModel);

    connect(this, &MailEngine::selectedChanged, this, [this]() {
        m_messageModel->setSelection(m_selection);
        if (m_searchKept && !m_savedSearch.isEmpty()) {
            m_searchAgain.start();
        }
    });

    // IDLE brings new mail to the Inbox as it arrives; the other folders
    // are looked at every five minutes.
    // Each account's own "Check for new mail": looked at once a minute.
    m_pollTimer.setInterval(60 * 1000);
    connect(&m_pollTimer, &QTimer::timeout, this, &MailEngine::pollDue);
    m_pollTimer.start();

    // Snoozed mail comes back on time, unread, at the top. The timer is set
    // for the next one due, so nothing is redone while none is.
    m_snoozeTimer.setSingleShot(true);
    connect(&m_snoozeTimer, &QTimer::timeout, this, [this]() {
        if (searching() || m_folderRole == QLatin1String("outbox")) {
            armSnooze();
        } else {
            showFolderRows();
        }
    });

    // The connection to the server rarely survives sleep, and nothing else
    // would notice until the next poll.
    QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
                                         QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("PrepareForSleep"), this,
                                         SLOT(onPrepareForSleep(bool)));
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive) {
                refreshIfStale(60);
            }
        });
    }

    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability)) {
        auto *info = QNetworkInformation::instance();
        m_networkUp = info->reachability() != QNetworkInformation::Reachability::Disconnected;
        connect(info, &QNetworkInformation::reachabilityChanged, this, [this](QNetworkInformation::Reachability r) {
            m_networkUp = r != QNetworkInformation::Reachability::Disconnected;
            updateOnline();
        });
    }
    m_online = m_networkUp && !WorkOffline::instance()->active();
    if (WorkOffline::instance()->active()) {
        camel_session_set_online(Session::instance().camel(), FALSE);
    }
    connect(WorkOffline::instance(), &WorkOffline::activeChanged, this, &MailEngine::applyWorkOffline);

    connect(&m_store, &AccountStore::changed, this, &MailEngine::accountsChanged);
    for (const Account &account : m_store.accounts()) {
        startAccount(account);
    }
    rebuildFolderModel();
}

QVariantList MailEngine::accountList() const
{
    QVariantList list;
    for (const Account &a : m_store.accounts()) {
        QVariantMap map = a.toMap();
        const Live live = m_live.value(a.id);
        map.insert(QStringLiteral("problem"), live.problem);
        map.insert(QStringLiteral("problemKind"), live.problemKind);
        map.insert(QStringLiteral("connected"), live.connected);
        map.insert(QStringLiteral("isDefault"), a.id == defaultAccount());
        list.append(map);
    }
    return list;
}

QString MailEngine::folderTitle() const
{
    if (const SavedSearch *saved = m_saved.find(m_savedSearch)) {
        return saved->title();
    }
    if (searching()) {
        return tr("Search results");
    }
    if (m_folderAccount.isEmpty()) {
        return roleName(m_folderRole);
    }
    return folderLabel(m_folderAccount, m_folderFullName);
}

QString MailEngine::folderLabel(const QString &accountId, const QString &fullName) const
{
    for (const FolderEntry &e : m_live.value(accountId).folders) {
        if (e.fullName == fullName) {
            return e.displayName;
        }
    }
    return fullName.section(QLatin1Char('/'), -1);
}

void MailEngine::select(const QString &key)
{
    if (key == m_selected) {
        return;
    }
    const QString previous = m_selected;
    m_selected = key;
    m_selection = key.isEmpty() ? QStringList() : QStringList{key};
    m_anchor = key;
    Q_EMIT selectedChanged();
    // Outlook's choices (Settings > Layout > Mark as read): seconds open
    // before it counts as read (2 by default, so arrowing past a message
    // doesn't), -1 when the selection moves on, -2 never.
    const int markRead = QSettings().value(QStringLiteral("mail/markRead"), 2).toInt();
    // A conversation opens with its unread messages unfolded, so they are
    // all read with it.
    const auto markIfUnread = [this](const QString &k) {
        for (const QString &m : m_messageModel->conversationKeys({k})) {
            if (const MessageRow *r = m_messageModel->row(m); r && r->unread) {
                setRead(m, true);
            }
        }
    };
    if (markRead == -1) {
        if (!previous.isEmpty()) {
            markIfUnread(previous);
        }
    } else if (markRead == 0 && !key.isEmpty()) {
        markIfUnread(key);
    } else if (markRead > 0) {
        QTimer::singleShot(markRead * 1000, this, [this, key, markIfUnread]() {
            if (key == m_selected) {
                markIfUnread(key);
            }
        });
    }
}

QString MailEngine::afterRemoving(const QString &key) const
{
    const QString after = QSettings().value(QStringLiteral("mail/afterRemove"), QStringLiteral("next")).toString();
    if (after == QLatin1String("list")) {
        return {};
    }
    return m_messageModel->neighbour(key, after == QLatin1String("previous"));
}

int MailEngine::trackersThisWeek() const
{
    QSettings settings;
    int sum = 0;
    const QDate today = QDate::currentDate();
    for (int i = 0; i < 7; ++i) {
        sum += settings.value(QLatin1String(trackerDayKey(today.addDays(-i)))).toInt();
    }
    return sum;
}

void MailEngine::countTrackers(int blocked, const QString &messageId)
{
    if (blocked <= 0) {
        return;
    }
    QSettings settings;
    const QString seen = QStringLiteral("trackersCounted/") + QString::number(qHash(messageId), 16);
    if (settings.contains(seen)) {
        return;
    }
    settings.setValue(seen, QDate::currentDate());
    // Only this week's are worth remembering.
    settings.beginGroup(QStringLiteral("trackersCounted"));
    for (const QString &k : settings.childKeys()) {
        if (settings.value(k).toDate() < QDate::currentDate().addDays(-8)) {
            settings.remove(k);
        }
    }
    settings.endGroup();
    const char *key = trackerDayKey(QDate::currentDate());
    settings.setValue(QLatin1String(key), settings.value(QLatin1String(key)).toInt() + blocked);
    Q_EMIT trackersChanged();
}

QString MailEngine::systemFullName()
{
    const passwd *pw = getpwuid(getuid());
    if (!pw || !pw->pw_gecos) {
        return {};
    }
    return QString::fromLocal8Bit(pw->pw_gecos).section(QLatin1Char(','), 0, 0).trimmed();
}

int MailEngine::photosCleaned() const
{
    return QSettings().value(QStringLiteral("privacy/photosCleaned")).toInt();
}

void MailEngine::countCleanedPhotos(int photos)
{
    if (photos > 0) {
        QSettings settings;
        settings.setValue(QStringLiteral("privacy/photosCleaned"), settings.value(QStringLiteral("privacy/photosCleaned")).toInt() + photos);
        Q_EMIT trackersChanged();
    }
}

QVariantList MailEngine::problems() const
{
    QVariantList list;
    for (const Account &a : m_store.accounts()) {
        const Live &live = m_live[a.id];
        if (!live.problem.isEmpty()) {
            list.append(QVariantMap{{QStringLiteral("accountId"), a.id},
                                    {QStringLiteral("name"), a.name},
                                    {QStringLiteral("kind"), live.problemKind},
                                    {QStringLiteral("text"), live.problem}});
        }
    }
    return list;
}

int MailEngine::outboxCount() const
{
    int n = 0;
    for (const Account &a : m_store.accounts()) {
        n += QDir(outboxDir(a.id)).entryList({QStringLiteral("*.eml")}, QDir::Files).size();
    }
    return n;
}

void MailEngine::run(std::function<void()> work, std::function<void()> done)
{
    QPointer<MailEngine> self(this);
    QThreadPool::globalInstance()->start([self, work, done]() {
        work();
        if (done && self) {
            QMetaObject::invokeMethod(self, done, Qt::QueuedConnection);
        }
    });
}

void MailEngine::runLocal(std::function<void()> work, std::function<void()> done)
{
    QPointer<MailEngine> self(this);
    m_localPool.start([self, work, done]() {
        work();
        if (done && self) {
            QMetaObject::invokeMethod(self, done, Qt::QueuedConnection);
        }
    });
}

namespace
{
// Camel counts the age limit in its own units; the slider's steps are whole
// days, weeks, months or years.
CamelTimeUnit keepUnit(int days)
{
    if (days >= 365) {
        return CAMEL_TIME_UNIT_YEARS;
    }
    if (days >= 30) {
        return CAMEL_TIME_UNIT_MONTHS;
    }
    if (days % 7 == 0 && days > 0) {
        return CAMEL_TIME_UNIT_WEEKS;
    }
    return CAMEL_TIME_UNIT_DAYS;
}

int keepValue(int days)
{
    if (days <= 0) {
        return 1;
    }
    switch (keepUnit(days)) {
    case CAMEL_TIME_UNIT_YEARS:
        return days / 365;
    case CAMEL_TIME_UNIT_MONTHS:
        return qMax(1, qRound(days / 30.4));
    case CAMEL_TIME_UNIT_WEEKS:
        return days / 7;
    default:
        return days;
    }
}
}

namespace
{
GSocketConnectable *newConnectable(CamelNetworkService *service)
{
    CamelSettings *settings = camel_service_ref_settings(CAMEL_SERVICE(service));
    gchar *host = camel_network_settings_dup_host_ensure_ascii(CAMEL_NETWORK_SETTINGS(settings));
    const guint16 port = camel_network_settings_get_port(CAMEL_NETWORK_SETTINGS(settings));
    g_object_unref(settings);
    GSocketConnectable *address = host && *host ? mailAddressNew(QString::fromUtf8(host), port) : nullptr;
    g_free(host);
    return address;
}

// Has Camel connect to the address that answers (mailaddress.h). In place of
// the function rather than with camel_network_service_set_connectable, which
// Camel undoes at every disconnect.
void useMailAddress(CamelService *service)
{
    auto *iface = CAMEL_NETWORK_SERVICE_GET_INTERFACE(service);
    if (iface->new_connectable != newConnectable) {
        iface->new_connectable = newConnectable;
    }
}
}

void MailEngine::configure(CamelService *store, CamelService *smtp, const Account &account) const
{
    if (store) {
        useMailAddress(store);
        CamelSettings *settings = camel_service_ref_settings(store);
        g_object_set(settings,
                     "host", account.imapHost.toUtf8().constData(),
                     "port", guint(account.imapPort),
                     "user", account.user.toUtf8().constData(),
                     "security-method", securityOf(account.imapSecurity),
                     "use-idle", account.checkEvery == 0,
                     "check-all", TRUE,
                     "use-subscriptions", FALSE,
                     "stay-synchronized", account.keepAll,
                     "limit-by-age", account.keepAll && account.keepDays > 0,
                     "limit-unit", keepUnit(account.keepDays),
                     "limit-value", keepValue(account.keepDays),
                     "auth-mechanism", account.signsInWithOAuth() ? "XOAUTH2" : nullptr,
                     nullptr);
        g_object_unref(settings);
    }
    if (smtp) {
        useMailAddress(smtp);
        const QByteArray mechanism = account.smtpMechanism.toLatin1();
        CamelSettings *settings = camel_service_ref_settings(smtp);
        g_object_set(settings,
                     "host", account.smtpHost.toUtf8().constData(),
                     "port", guint(account.smtpPort),
                     "user", (account.smtpUser.isEmpty() ? account.user : account.smtpUser).toUtf8().constData(),
                     "security-method", securityOf(account.smtpSecurity),
                     "auth-mechanism", account.signsInWithOAuth() ? "XOAUTH2" : account.smtpSignIn ? mechanism.constData() : nullptr,
                     nullptr);
        g_object_unref(settings);
    }
}

void MailEngine::startAccount(const Account &account)
{
    CamelSession *session = Session::instance().camel();
    // Workers read m_live under the folder lock, so changes to it here take
    // the lock too.
    QMutexLocker lock(&m_folderLock);
    Live &live = m_live[account.id];
    GError *error = nullptr;
    if (!live.store) {
        CamelService *service = camel_session_add_service(session, account.id.toUtf8().constData(), "imapx", CAMEL_PROVIDER_STORE, &error);
        if (!service) {
            const QString text = plainError(error, tr("Mail couldn't start this account. Close Mail and open it again."));
            g_clear_error(&error);
            lock.unlock();
            setProblem(account.id, QStringLiteral("unreachable"), text);
            return;
        }
        live.store = CAMEL_STORE(service);
        watchStore(live.store);
        // Offline until it has its password: what is kept on this PC shows
        // at once, and nothing tries the server without a password.
        camel_offline_store_set_online_sync(CAMEL_OFFLINE_STORE(service), FALSE, nullptr, nullptr);
    }
    if (!live.smtp) {
        live.smtp = camel_session_add_service(session, (account.id + QStringLiteral(".smtp")).toUtf8().constData(), "smtp", CAMEL_PROVIDER_TRANSPORT, &error);
        g_clear_error(&error);
    }
    configure(CAMEL_SERVICE(live.store), live.smtp, account);
    lock.unlock();
    Session::instance().setOAuth(account.id, account.auth);

    // The cached folders and mail show straight away, before the password
    // store answers and the server is reached.
    listFolders(account.id);
    const QString id = account.id;
    m_store.readPassword(id, [this, id](const QString &password) {
        if (password.isEmpty()) {
            setProblem(id, QStringLiteral("password"), tr("Wild OS Mail needs your password again."));
            return;
        }
        Session::instance().setPassword(id, password);
        connectAccount(id);
    });
}

void MailEngine::stopAccount(const QString &id)
{
    Live live;
    {
        QMutexLocker lock(&m_folderLock);
        live = m_live.take(id);
        for (auto it = m_folderCache.begin(); it != m_folderCache.end();) {
            if (it.key().startsWith(id + keySep)) {
                m_watched.remove(it.value());
                g_object_unref(it.value());
                it = m_folderCache.erase(it);
            } else {
                ++it;
            }
        }
    }
    CamelSession *session = Session::instance().camel();
    if (live.store) {
        CamelService *service = CAMEL_SERVICE(live.store);
        run([service]() {
            camel_service_disconnect_sync(service, FALSE, nullptr, nullptr);
        }, [session, service]() {
            camel_session_remove_service(session, service);
        });
    }
    if (live.smtp) {
        camel_session_remove_service(session, live.smtp);
    }
}

void MailEngine::connectAccount(const QString &id)
{
    if (!m_live.contains(id) || !m_online) {
        return;
    }
    const Account *found = m_store.find(id);
    if (!found || !m_live[id].store) {
        return;
    }
    CamelStore *store = m_live[id].store;
    g_object_ref(store);
    const int servers = m_live[id].servers;
    const ConnectionCheck::Server server = incomingOf(*found);
    if (!m_live[id].connecting) {
        QMutexLocker lock(&m_folderLock);
        m_live[id].connecting.reset(g_cancellable_new(), g_object_unref);
    }
    const std::shared_ptr<GCancellable> connecting = m_live[id].connecting;
    auto problem = std::make_shared<QString>();
    auto kind = std::make_shared<QString>();
    ++m_loading;
    Q_EMIT loadingChanged();
    run([store, server, connecting, problem, kind]() {
        GError *error = nullptr;
        camel_offline_store_set_online_sync(CAMEL_OFFLINE_STORE(store), TRUE, connecting.get(), nullptr);
        if (g_cancellable_is_cancelled(connecting.get())) {
            return;
        }
        if (!camel_service_connect_sync(CAMEL_SERVICE(store), connecting.get(), &error)) {
            if (g_cancellable_is_cancelled(connecting.get())) {
                g_clear_error(&error);
                return;
            }
            const bool auth = error && error->domain == CAMEL_SERVICE_ERROR && error->code == CAMEL_SERVICE_ERROR_CANT_AUTHENTICATE;
            *problem = auth ? plainError(error, {}) : serverError(server, error, tr("Couldn't reach your email provider."));
            *kind = auth ? QStringLiteral("password") : QStringLiteral("unreachable");
            g_clear_error(&error);
        }
    }, [this, id, store, servers, problem, kind]() {
        g_object_unref(store);
        --m_loading;
        Q_EMIT loadingChanged();
        if (!m_live.contains(id) || m_live[id].servers != servers) {
            return;
        }
        if (!problem->isEmpty()) {
            qCWarning(mailLog) << "account" << id << "couldn't connect:" << *problem;
            setProblem(id, *kind, *kind == QLatin1String("password") ? tr("The password wasn't accepted. Sign in again to keep getting mail.") : *problem);
            return;
        }
        {
            QMutexLocker lock(&m_folderLock);
            m_live[id].connected = true;
            m_live[id].fetchedAfterConnect = false;
        }
        Q_EMIT accountsChanged();
        setProblem(id, {}, {});
        listFolders(id);
        reloadMessages();
        // Now it can reach the server: fetch what arrived while Mail was
        // closed, for the open folder and the counts of the rest.
        refresh();
        // Mail kept on this PC for reading offline and searching. Camel
        // downloads what is missing in the background.
        const Account *account = m_store.find(id);
        if (account && account->keepAll) {
            CamelStore *s = m_live[id].store;
            g_object_ref(s);
            ++m_downloading;
            setSyncStatus(tr("Downloading mail"));
            run([s]() {
                camel_offline_store_prepare_for_offline_sync(CAMEL_OFFLINE_STORE(s), nullptr, nullptr);
                g_object_unref(s);
            }, [this]() {
                SearchIndex::instance().backfill(this, 5000);
                if (--m_downloading <= 0) {
                    m_downloading = 0;
                    setSyncStatus({});
                }
            });
        }
    });
}

void MailEngine::setProblem(const QString &id, const QString &kind, const QString &text)
{
    if (!m_live.contains(id)) {
        return;
    }
    {
        QMutexLocker lock(&m_folderLock);
        Live &live = m_live[id];
        if (live.problem == text && live.problemKind == kind) {
            return;
        }
        live.problem = text;
        live.problemKind = kind;
    }
    Q_EMIT problemsChanged();
    Q_EMIT accountsChanged();
}

void MailEngine::setSyncStatus(const QString &status)
{
    if (status != m_syncStatus) {
        m_syncStatus = status;
        Q_EMIT syncStatusChanged();
    }
}

void MailEngine::updateOnline()
{
    setOnline(m_networkUp && !WorkOffline::instance()->active());
}

// Going offline by choice, the accounts are still connected, and IMAP IDLE
// keeps each connection open: every store is taken offline, which closes
// it, and stays so until connectAccount brings it back.
void MailEngine::applyWorkOffline()
{
    updateOnline();
    if (!WorkOffline::instance()->active()) {
        return;
    }
    QMutexLocker lock(&m_folderLock);
    for (const Live &live : std::as_const(m_live)) {
        if (!live.store) {
            continue;
        }
        CamelOfflineStore *store = CAMEL_OFFLINE_STORE(live.store);
        g_object_ref(store);
        run([store]() {
            // Turned off again before this ran: connectAccount has it.
            if (WorkOffline::instance()->active()) {
                camel_offline_store_set_online_sync(store, FALSE, nullptr, nullptr);
            }
            g_object_unref(store);
        });
    }
}

void MailEngine::setOnline(bool online)
{
    if (online == m_online) {
        return;
    }
    m_online = online;
    camel_session_set_online(Session::instance().camel(), online);
    Q_EMIT onlineChanged();
    if (online) {
        for (const QString &id : m_live.keys()) {
            if (!Session::instance().password(id).isEmpty()) {
                connectAccount(id);
            }
        }
    } else {
        QMutexLocker lock(&m_folderLock);
        for (Live &live : m_live) {
            live.connected = false;
        }
    }
}

namespace
{
// Each account's folder list as Mail last had it from the server. Camel's
// own saved list can't be read before the account signs in: the store goes
// online by itself as soon as the network is there, and then asks the
// server, which fails until the password arrives. So the Inbox stayed empty
// until the first sync. With this copy the folders, and the mail kept in
// them, show the moment Mail opens.
QString savedFoldersPath(const QString &id)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/wildos-mail/") + id
        + QStringLiteral("/wildos-folders.json");
}

QList<FolderEntry> readSavedFolders(const QString &id)
{
    QList<FolderEntry> out;
    QFile file(savedFoldersPath(id));
    if (!file.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QJsonArray list = QJsonDocument::fromJson(file.readAll()).array();
    for (const QJsonValue &v : list) {
        const QJsonObject o = v.toObject();
        FolderEntry e;
        e.accountId = id;
        e.fullName = o.value(QStringLiteral("fullName")).toString();
        e.displayName = o.value(QStringLiteral("name")).toString();
        e.role = o.value(QStringLiteral("role")).toString();
        e.depth = o.value(QStringLiteral("depth")).toInt();
        e.unread = o.value(QStringLiteral("unread")).toInt();
        e.total = o.value(QStringLiteral("total")).toInt();
        if (!e.fullName.isEmpty()) {
            out.append(e);
        }
    }
    return out;
}

void saveFolders(const QString &id, const QList<FolderEntry> &entries)
{
    QJsonArray list;
    for (const FolderEntry &e : entries) {
        list.append(QJsonObject{
            {QStringLiteral("fullName"), e.fullName},
            {QStringLiteral("name"), e.displayName},
            {QStringLiteral("role"), e.role},
            {QStringLiteral("depth"), e.depth},
            {QStringLiteral("unread"), e.unread},
            {QStringLiteral("total"), e.total},
        });
    }
    const QString path = savedFoldersPath(id);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
}

void MailEngine::listFolders(const QString &id)
{
    if (!m_live.contains(id)) {
        return;
    }
    const Account *account = m_store.find(id);
    if (!account) {
        return;
    }
    CamelStore *store = m_live[id].store;
    g_object_ref(store);
    const QString provider = account->provider;
    auto entries = std::make_shared<QList<FolderEntry>>();
    // Before the account connects this reads the folder list kept on this
    // PC; afterwards it asks the server.
    const bool connected = m_live[id].connected;
    const auto start = connected ? &MailEngine::run : &MailEngine::runLocal;
    (this->*start)([store, id, provider, entries, connected]() {
        if (!connected) {
            *entries = readSavedFolders(id);
            if (!entries->isEmpty()) {
                g_object_unref(store);
                return;
            }
        }
        GError *error = nullptr;
        CamelFolderInfo *root = camel_store_get_folder_info_sync(store, nullptr,
                                                                 CamelStoreGetFolderInfoFlags(CAMEL_STORE_FOLDER_INFO_RECURSIVE | CAMEL_STORE_FOLDER_INFO_SUBSCRIBED),
                                                                 nullptr, &error);
        g_clear_error(&error);
        QList<FolderEntry> special;
        QList<FolderEntry> rest;
        std::function<void(CamelFolderInfo *, int)> walk = [&](CamelFolderInfo *fi, int depth) {
            for (; fi; fi = fi->next) {
                const QString full = str(fi->full_name);
                // Camel's own virtual Trash and Junk stand in for servers
                // without them; the server's real folders are what people
                // know.
                if (full.startsWith(QLatin1String(".#evolution")) || (fi->flags & CAMEL_FOLDER_VIRTUAL)) {
                    continue;
                }
                const bool container = fi->flags & CAMEL_FOLDER_NOSELECT;
                if (!container) {
                    FolderEntry e;
                    e.accountId = id;
                    e.fullName = full;
                    e.role = roleOf(fi, provider);
                    if (e.role == QLatin1String("all")) {
                        e.role = QStringLiteral("folder");
                    }
                    e.displayName = roleName(e.role);
                    if (e.displayName.isEmpty()) {
                        e.displayName = str(fi->display_name);
                    }
                    e.unread = qMax(0, fi->unread);
                    e.total = qMax(0, fi->total);
                    if (e.role == QLatin1String("folder")) {
                        e.depth = depth;
                        rest.append(e);
                    } else if (std::none_of(special.cbegin(), special.cend(), [&](const FolderEntry &s) { return s.role == e.role; })) {
                        special.append(e);
                    } else {
                        rest.append(e);
                    }
                }
                // Gmail's "[Gmail]" holds the special folders; its children
                // sit at the top level rather than under a folder that can't
                // be opened.
                walk(fi->child, container ? depth : depth + 1);
            }
        };
        walk(root, 0);
        if (root) {
            camel_folder_info_free(root);
        }
        // Drafts show how many there are; the server's count can still
        // include ones replaced a moment ago, so ask the folder itself.
        for (FolderEntry &e : special) {
            if (e.role != QLatin1String("drafts")) {
                continue;
            }
            CamelFolder *folder = camel_store_get_folder_sync(store, e.fullName.toUtf8().constData(), CamelStoreGetFolderFlags(0), nullptr, nullptr);
            if (folder) {
                e.total = qMax(0, camel_folder_get_message_count(folder) - camel_folder_get_deleted_message_count(folder));
                g_object_unref(folder);
            }
        }
        std::stable_sort(special.begin(), special.end(), [](const FolderEntry &a, const FolderEntry &b) {
            return roleOrder(a.role) < roleOrder(b.role);
        });
        *entries = special + rest;
        if (connected && !entries->isEmpty()) {
            saveFolders(id, *entries);
        }
        g_object_unref(store);
    }, [this, id, entries]() {
        if (!m_live.contains(id)) {
            return;
        }
        bool fetch = false;
        const QString viewedBefore = roleFullName(id, m_folderRole);
        {
            QMutexLocker lock(&m_folderLock);
            Live &live = m_live[id];
            live.folders = *entries;
            fetch = live.connected && !live.fetchedAfterConnect && !entries->isEmpty();
            if (fetch) {
                live.fetchedAfterConnect = true;
            }
        }
        if (fetch) {
            for (const auto &[account, full] : currentFolders()) {
                if (account != id) {
                    continue;
                }
                const QString a = account;
                const QString f = full;
                run([this, a, f]() {
                    if (CamelFolder *folder = folderSync(a, f, nullptr)) {
                        camel_folder_refresh_info_sync(folder, nullptr, nullptr);
                    }
                }, [this]() {
                    reloadMessages();
                });
            }
        }
        // With another folder open the Inbox is still fetched and read, or new
        // mail in it would get no notification, rule or muting until it is
        // opened. Fetched first, so that what was there already doesn't look
        // new, and always: the refresh above only reaches folders Camel has
        // open by then, and rows read before connecting were let wait.
        const QString inbox = roleFullName(id, QStringLiteral("inbox"));
        if (fetch && !inbox.isEmpty()) {
            const bool viewed = onView(id, inbox);
            run([this, id, inbox, viewed]() {
                CamelFolder *folder = viewed ? nullptr : folderSync(id, inbox, nullptr);
                if (folder) {
                    camel_folder_refresh_info_sync(folder, nullptr, nullptr);
                }
            }, [this, id, inbox]() {
                if (m_live.contains(id) && !onView(id, inbox)) {
                    readFolder(id, inbox, -1);
                }
            });
        }
        if (m_countSaved && !m_savedTimer.isActive()) {
            m_savedTimer.start(2000);
        }
        // The first folder list after start-up: open the Inbox, or whichever
        // of Favourites was open last time. Later lists only read it again
        // if this account's folder for it changed.
        if (m_folderAccount.isEmpty() && m_folderFullName.isEmpty() && roleFullName(id, m_folderRole) != viewedBefore) {
            reloadMessages();
        }
        if (m_restoringFolder && m_folderAccount == id && !entries->isEmpty()) {
            m_restoringFolder = false;
            const auto found = std::find_if(entries->cbegin(), entries->cend(), [this](const FolderEntry &e) {
                return e.fullName == m_folderFullName;
            });
            if (found == entries->cend()) {
                // Deleted or renamed somewhere else since.
                openFolder({}, QStringLiteral("inbox"));
            } else {
                m_folderRole = found->role;
                Q_EMIT folderChanged();
            }
        }
        rebuildFolderModel();
        Q_EMIT rowsPendingChanged();
    });
}

void MailEngine::rebuildFolderModel()
{
    QList<FolderEntry> entries;
    const QList<Account> &accounts = m_store.accounts();
    if (accounts.isEmpty()) {
        m_folderModel->reset({});
        return;
    }

    // Favourites: Inbox, Sent items and Drafts across every account.
    FolderEntry fav;
    fav.kind = FolderEntry::Header;
    fav.displayName = tr("Favourites");
    fav.expanded = m_expanded.value(QString(), true);
    entries.append(fav);
    if (fav.expanded) {
        for (const QString &role : {QStringLiteral("inbox"), QStringLiteral("sent"), QStringLiteral("drafts")}) {
            FolderEntry e;
            e.fullName = role;
            e.role = role;
            e.displayName = roleName(role);
            e.depth = 1;
            for (const Account &a : accounts) {
                for (const FolderEntry &f : m_live.value(a.id).folders) {
                    if (f.role == role) {
                        e.unread += f.unread;
                        e.total += f.total;
                    }
                }
            }
            entries.append(e);
        }
        // Folders added to Favourites, in the order they were added.
        for (const QString &item : QSettings().value(QStringLiteral("mail/favourites")).toStringList()) {
            const QString accountId = item.section(keySep, 0, 0);
            const QString fullName = item.section(keySep, 1);
            for (const FolderEntry &f : m_live.value(accountId).folders) {
                if (f.fullName == fullName) {
                    FolderEntry e = f;
                    e.accountId = accountId;
                    e.depth = 1;
                    entries.append(e);
                }
            }
        }
    }

    if (!m_saved.all().isEmpty()) {
        FolderEntry searches;
        searches.kind = FolderEntry::Header;
        searches.accountId = SavedSearches::group;
        searches.displayName = tr("Saved searches");
        searches.expanded = m_expanded.value(searches.accountId, true);
        entries.append(searches);
        for (const SavedSearch &s : m_saved.all()) {
            if (!searches.expanded) {
                break;
            }
            FolderEntry e;
            e.kind = FolderEntry::Search;
            e.fullName = s.id;
            e.displayName = s.title();
            e.role = s.ready;
            e.depth = 1;
            QSet<quint64> unread;
            for (const QSet<quint64> &ids : m_savedUnread.value(s.id)) {
                unread.unite(ids);
            }
            e.unread = int(unread.size());
            entries.append(e);
        }
    }

    for (const Account &a : accounts) {
        FolderEntry header;
        header.kind = FolderEntry::Header;
        header.accountId = a.id;
        header.displayName = a.name;
        header.expanded = m_expanded.value(a.id, accounts.size() == 1 || &a == &accounts.first());
        entries.append(header);
        if (!header.expanded) {
            continue;
        }
        QList<FolderEntry> folders = m_live.value(a.id).folders;
        const int queued = QDir(outboxDir(a.id)).entryList({QStringLiteral("*.eml")}, QDir::Files).size();
        if (queued > 0) {
            FolderEntry outbox;
            outbox.accountId = a.id;
            outbox.fullName = QStringLiteral(".outbox");
            outbox.role = QStringLiteral("outbox");
            outbox.displayName = roleName(outbox.role);
            outbox.total = queued;
            int at = 0;
            while (at < folders.size() && roleOrder(folders[at].role) <= roleOrder(outbox.role)) {
                ++at;
            }
            folders.insert(at, outbox);
        }
        const QList<FolderEntry> nested = nestFolders(folders, [this, &a](const QString &fullName) {
            return m_closedFolders.contains(a.id + keySep + fullName);
        });
        for (FolderEntry f : nested) {
            f.depth += 1;
            entries.append(f);
        }
        FolderEntry create;
        create.kind = FolderEntry::Create;
        create.accountId = a.id;
        create.displayName = tr("Create new folder");
        entries.append(create);
    }
    m_folderModel->reset(entries);
}

void MailEngine::toggleExpanded(const QString &accountId)
{
    const bool now = m_expanded.value(accountId, accountId.isEmpty() || accountId == SavedSearches::group || m_store.accounts().size() == 1
                                                     || (!m_store.accounts().isEmpty() && m_store.accounts().first().id == accountId));
    m_expanded.insert(accountId, !now);
    QVariantMap kept;
    for (auto it = m_expanded.cbegin(); it != m_expanded.cend(); ++it) {
        kept.insert(it.key(), it.value());
    }
    QSettings().setValue(QStringLiteral("mail/expanded"), kept);
    rebuildFolderModel();
}

void MailEngine::toggleFolder(const QString &accountId, const QString &fullName)
{
    const QString key = accountId + keySep + fullName;
    if (!m_closedFolders.remove(key)) {
        m_closedFolders.insert(key);
    }
    QSettings().setValue(QStringLiteral("mail/closedFolders"), QStringList(m_closedFolders.cbegin(), m_closedFolders.cend()));
    rebuildFolderModel();
}

int MailEngine::accountIndex(const QString &accountId) const
{
    const QList<Account> &accounts = m_store.accounts();
    for (int i = 0; i < accounts.size(); ++i) {
        if (accounts.at(i).id == accountId) {
            return i;
        }
    }
    return -1;
}

void MailEngine::moveAccount(const QString &accountId, int to)
{
    const QList<Account> &accounts = m_store.accounts();
    // An account nobody has opened or closed is open only while it is the
    // first one. Moving must not open or close any, so each keeps what it
    // shows now.
    for (const Account &a : accounts) {
        if (!m_expanded.contains(a.id)) {
            m_expanded.insert(a.id, accounts.size() == 1 || &a == &accounts.first());
        }
    }
    m_store.move(accountId, to);
    rebuildFolderModel();
}

QString MailEngine::roleFullName(const QString &accountId, const QString &role) const
{
    for (const FolderEntry &f : m_live.value(accountId).folders) {
        if (f.role == role) {
            return f.fullName;
        }
    }
    return {};
}

QList<QPair<QString, QString>> MailEngine::currentFolders() const
{
    QList<QPair<QString, QString>> list;
    if (m_folderAccount.isEmpty()) {
        for (const Account &a : m_store.accounts()) {
            const QString full = roleFullName(a.id, m_folderRole);
            if (!full.isEmpty()) {
                list.append({a.id, full});
            }
        }
    } else if (m_folderRole != QLatin1String("outbox")) {
        list.append({m_folderAccount, m_folderFullName});
    }
    return list;
}

QList<QPair<QString, QString>> MailEngine::companionFolders() const
{
    QList<QPair<QString, QString>> list;
    if (!m_messageModel->conversations()) {
        return list;
    }
    const QList<QPair<QString, QString>> viewed = currentFolders();
    for (const auto &[accountId, full] : viewed) {
        const QString sent = roleFullName(accountId, QStringLiteral("sent"));
        const QPair<QString, QString> folder{accountId, sent};
        if (!sent.isEmpty() && !viewed.contains(folder) && !list.contains(folder)) {
            list.append(folder);
        }
    }
    return list;
}

bool MailEngine::onView(const QString &accountId, const QString &full) const
{
    const QPair<QString, QString> folder{accountId, full};
    return currentFolders().contains(folder) || companionFolders().contains(folder);
}

void MailEngine::openLastFolder()
{
    QSettings settings;
    const QString account = settings.value(QStringLiteral("mail/folderAccount")).toString();
    const QString folder = settings.value(QStringLiteral("mail/folder")).toString();
    if (account.isEmpty()) {
        const bool favourite = folder == QLatin1String("sent") || folder == QLatin1String("drafts");
        openFolder({}, favourite ? folder : QStringLiteral("inbox"));
    } else if (!m_store.find(account) || folder.isEmpty() || folder == QLatin1String(".outbox")) {
        // The account has gone, or it was the Outbox, which is only there
        // while something waits in it.
        openFolder({}, QStringLiteral("inbox"));
    } else {
        openFolder(account, folder);
        m_restoringFolder = true;
        // Its account is shown open, so the folder can be seen in the pane.
        if (!m_expanded.contains(account)) {
            m_expanded.insert(account, true);
        }
    }
}

void MailEngine::openFolder(const QString &accountId, const QString &fullName)
{
    m_restoringFolder = false;
    QSettings settings;
    settings.setValue(QStringLiteral("mail/folderAccount"), accountId);
    settings.setValue(QStringLiteral("mail/folder"), fullName);
    m_searchText.clear();
    m_searchShown = false;
    leaveSavedSearch();
    m_folderAccount = accountId;
    if (accountId.isEmpty()) {
        m_folderRole = fullName;
        m_folderFullName.clear();
    } else {
        m_folderFullName = fullName;
        m_folderRole = QStringLiteral("folder");
        for (const FolderEntry &f : m_live.value(accountId).folders) {
            if (f.fullName == fullName) {
                m_folderRole = f.role;
            }
        }
        if (fullName == QLatin1String(".outbox")) {
            m_folderRole = QStringLiteral("outbox");
        }
    }
    m_messageModel->setFilter(QStringLiteral("all"));
    m_messageModel->reset({});
    m_selected.clear();
    Q_EMIT selectedChanged();
    Q_EMIT searchChanged();
    Q_EMIT folderChanged();
    reloadMessages();

    // Opening a folder asks the server for anything new in it.
    for (const auto &[account, full] : currentFolders()) {
        if (!m_online || !m_live.value(account).connected) {
            continue;
        }
        const QString a = account;
        const QString f = full;
        run([this, a, f]() {
            GError *error = nullptr;
            if (CamelFolder *folder = folderSync(a, f, &error)) {
                camel_folder_refresh_info_sync(folder, nullptr, nullptr);
            }
            g_clear_error(&error);
        });
    }
}

void MailEngine::scheduleReload()
{
    m_reloadTimer.start();
}

CamelFolder *MailEngine::folderSync(const QString &accountId, const QString &fullName, GError **error)
{
    const QString cacheKey = accountId + keySep + fullName;
    CamelStore *store = nullptr;
    {
        QMutexLocker lock(&m_folderLock);
        if (CamelFolder *folder = m_folderCache.value(cacheKey)) {
            return folder;
        }
        store = m_live.value(accountId).store;
        if (!store) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, MailEngine::tr("No such account").toUtf8().constData());
            return nullptr;
        }
        g_object_ref(store);
    }
    CamelFolder *folder = camel_store_get_folder_sync(store, fullName.toUtf8().constData(), CamelStoreGetFolderFlags(0), nullptr, error);
    g_object_unref(store);
    if (!folder) {
        return nullptr;
    }
    QMutexLocker lock(&m_folderLock);
    if (CamelFolder *existing = m_folderCache.value(cacheKey)) {
        g_object_unref(folder);
        return existing;
    }
    m_folderCache.insert(cacheKey, folder);
    QMetaObject::invokeMethod(this, [this, folder]() {
        watchFolder(folder);
    }, Qt::QueuedConnection);
    return folder;
}

CamelFolder *MailEngine::roleFolderSync(const QString &accountId, const QString &role, GError **error)
{
    QString full;
    {
        QMutexLocker lock(&m_folderLock);
        full = roleFullName(accountId, role);
    }
    if (full.isEmpty()) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, MailEngine::tr("This account has no %1 folder").arg(role).toUtf8().constData());
        return nullptr;
    }
    return folderSync(accountId, full, error);
}

CamelService *MailEngine::transport(const QString &accountId) const
{
    return m_live.value(accountId).smtp;
}

void MailEngine::watchFolder(CamelFolder *folder)
{
    if (m_watched.contains(folder)) {
        return;
    }
    m_watched.insert(folder);
    g_signal_connect(folder, "changed", G_CALLBACK(&MailEngine::onFolderChanged), this);
}

void MailEngine::watchStore(CamelStore *store)
{
    for (const char *signal : {"folder-created", "folder-deleted", "folder-renamed", "folder-info-stale"}) {
        g_signal_connect(store, signal, G_CALLBACK(&MailEngine::onStoreChanged), this);
    }
}

namespace
{
QStringList uidList(GPtrArray *uids)
{
    QStringList out;
    if (uids) {
        out.reserve(uids->len);
        for (guint i = 0; i < uids->len; ++i) {
            out.append(str(static_cast<const char *>(uids->pdata[i])));
        }
    }
    return out;
}
}

// Camel says which messages came, went or changed; only those are read
// again, a moment later, together with whatever else changed meanwhile.
void MailEngine::onFolderChanged(CamelFolder *folder, CamelFolderChangeInfo *info, gpointer self)
{
    auto *engine = static_cast<MailEngine *>(self);
    CamelStore *store = camel_folder_get_parent_store(folder);
    const QString accountId = store ? str(camel_service_get_uid(CAMEL_SERVICE(store))) : QString();
    const QString full = str(camel_folder_get_full_name(folder));
    QStringList added, removed, changed;
    if (info) {
        added = uidList(info->uid_added);
        removed = uidList(info->uid_removed);
        changed = uidList(info->uid_changed);
    }
    QMetaObject::invokeMethod(engine, [engine, accountId, full, added, removed, changed]() {
        engine->noteFolderChange(accountId, full, added, removed, changed);
    }, Qt::QueuedConnection);
}

// A folder made, deleted or renamed: that account's folder list is read
// again.
void MailEngine::onStoreChanged(CamelStore *store, gpointer, gpointer self)
{
    auto *engine = static_cast<MailEngine *>(self);
    const QString accountId = str(camel_service_get_uid(CAMEL_SERVICE(store)));
    QMetaObject::invokeMethod(engine, [engine, accountId]() {
        engine->m_relist.insert(accountId);
        engine->scheduleReload();
    }, Qt::QueuedConnection);
}

void MailEngine::noteFolderChange(const QString &accountId, const QString &full, const QStringList &added, const QStringList &removed,
                                  const QStringList &changed)
{
    if (accountId.isEmpty() || !m_live.contains(accountId)) {
        return;
    }
    SearchIndex::instance().folderChanged(this, accountId, full, added, removed);
    savedSearchesMayChange(accountId, full);
    FolderChanges &c = m_folderChanges[accountId + keySep + full];
    c.accountId = accountId;
    c.full = full;
    for (const QString &uid : added + changed) {
        c.changed.insert(uid);
        c.removed.remove(uid);
    }
    for (const QString &uid : removed) {
        c.removed.insert(uid);
        c.changed.remove(uid);
    }
    // Camel said something changed without saying what, or so much changed
    // that reading the folder again is quicker.
    if ((added.isEmpty() && removed.isEmpty() && changed.isEmpty()) || c.changed.size() + c.removed.size() > 2000) {
        c.all = true;
    }
    scheduleReload();
}

void MailEngine::applyFolderChanges()
{
    const QSet<QString> relist = std::exchange(m_relist, {});
    for (const QString &id : relist) {
        listFolders(id);
    }
    QSet<QString> viewed;
    for (const auto &[accountId, full] : currentFolders() + companionFolders()) {
        viewed.insert(accountId + keySep + full);
    }
    const QStringList keys = m_folderChanges.keys();
    for (const QString &fk : keys) {
        // Applied once the read under way is done, so an older read never
        // lands on top of a newer change.
        if (m_folderBusy.value(fk) > 0) {
            continue;
        }
        const FolderChanges c = m_folderChanges.take(fk);
        if (!m_live.contains(c.accountId)) {
            continue;
        }
        const bool kept = m_folderRows.contains(fk);
        if (kept && !c.all) {
            readFolderChanges(c);
        } else if (kept || viewed.contains(fk)) {
            readFolder(c.accountId, c.full, viewed.contains(fk) && !searching() ? m_generation : -1);
        } else {
            recountFolder(c.accountId, c.full);
        }
    }
}

bool MailEngine::isOutgoingFolder(const QString &accountId, const QString &full) const
{
    const QString role = roleOfFolder(accountId, full);
    return role == QLatin1String("sent") || role == QLatin1String("drafts");
}

QString MailEngine::roleOfFolder(const QString &accountId, const QString &full) const
{
    for (const FolderEntry &f : m_live.value(accountId).folders) {
        if (f.fullName == full) {
            return f.role;
        }
    }
    return {};
}

void MailEngine::readFolderChanges(const FolderChanges &changes)
{
    const QString accountId = changes.accountId;
    const QString full = changes.full;
    const QString fk = accountId + keySep + full;
    const QStringList uids(changes.changed.cbegin(), changes.changed.cend());
    const bool outgoing = isOutgoingFolder(accountId, full);
    auto fresh = std::make_shared<QList<MessageRow>>();
    auto gone = std::make_shared<QSet<QString>>(changes.removed);
    auto failed = std::make_shared<bool>(false);
    ++m_folderBusy[fk];
    runLocal([this, accountId, full, uids, outgoing, fresh, gone, failed]() {
        CamelFolder *folder = folderSync(accountId, full, nullptr);
        if (!folder) {
            *failed = true;
            return;
        }
        const bool junk = full.contains(QLatin1String("Junk"), Qt::CaseInsensitive);
        for (const QString &uid : uids) {
            CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData());
            if (!mi) {
                gone->insert(uid);
                continue;
            }
            const guint32 flags = camel_message_info_get_flags(mi);
            if ((flags & (CAMEL_MESSAGE_DELETED | CAMEL_MESSAGE_JUNK)) && !junk) {
                gone->insert(uid);
            } else {
                MessageRow r = rowFrom(accountId, full, mi);
                r.outgoing = outgoing;
                fresh->append(r);
            }
            g_object_unref(mi);
        }
    }, [this, accountId, full, fk, fresh, gone, failed]() {
        if (--m_folderBusy[fk] <= 0) {
            m_folderBusy.remove(fk);
        }
        if (m_folderChanges.contains(fk)) {
            scheduleReload();
        }
        if (*failed || !m_folderRows.contains(fk) || !m_live.contains(accountId)) {
            return;
        }
        QList<MessageRow> &rows = m_folderRows[fk];
        QHash<QString, int> at;
        at.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            at.insert(rows.at(i).uid, i);
        }
        QSet<QString> freshKeys;
        QSet<QString> goneKeys;
        for (const MessageRow &r : std::as_const(*fresh)) {
            freshKeys.insert(r.key());
            if (const int i = at.value(r.uid, -1); i >= 0) {
                rows[i] = r;
            } else {
                at.insert(r.uid, rows.size());
                rows.append(r);
            }
        }
        if (!gone->isEmpty()) {
            for (const QString &uid : std::as_const(*gone)) {
                goneKeys.insert(accountId + keySep + full + keySep + uid);
            }
            rows.erase(std::remove_if(rows.begin(), rows.end(), [&gone](const MessageRow &r) {
                return gone->contains(r.uid);
            }), rows.end());
        }
        const QList<MessageRow> now = rows;
        m_correspondentsDirty = true;
        if (full.compare(QLatin1String("INBOX"), Qt::CaseInsensitive) == 0) {
            checkNewMail(accountId, now);
        } else if (roleOfFolder(accountId, full) == QLatin1String("junk")) {
            applyJunkLists(QStringLiteral("junk"), now);
        }
        countFolder(accountId, full);
        if (searching()) {
            patchSearch(*fresh, goneKeys);
            return;
        }
        if (onView(accountId, full)) {
            showFolderRows({}, freshKeys);
        }
    });
}

void MailEngine::countFolder(const QString &accountId, const QString &full)
{
    const auto rows = m_folderRows.constFind(accountId + keySep + full);
    if (rows == m_folderRows.cend()) {
        return;
    }
    const int unread = int(std::count_if(rows->cbegin(), rows->cend(), [this](const MessageRow &r) {
        return r.unread && (m_mutedBusy.isEmpty() || !m_mutedBusy.contains(r.key()));
    }));
    setFolderCounts(accountId, full, unread, int(rows->size()));
}

// A folder not on view and never read this session: Camel's own counts.
void MailEngine::recountFolder(const QString &accountId, const QString &full)
{
    auto unread = std::make_shared<int>(-1);
    auto total = std::make_shared<int>(-1);
    runLocal([this, accountId, full, unread, total]() {
        CamelFolder *folder = folderSync(accountId, full, nullptr);
        if (!folder) {
            return;
        }
        CamelFolderSummary *summary = camel_folder_get_folder_summary(folder);
        *unread = int(camel_folder_summary_get_unread_count(summary));
        *total = qMax(0, int(camel_folder_summary_get_saved_count(summary)) - int(camel_folder_summary_get_deleted_count(summary)));
    }, [this, accountId, full, unread, total]() {
        if (*unread >= 0) {
            setFolderCounts(accountId, full, *unread, *total);
        }
    });
}

void MailEngine::setFolderCounts(const QString &accountId, const QString &full, int unread, int total)
{
    {
        QMutexLocker lock(&m_folderLock);
        if (!m_live.contains(accountId)) {
            return;
        }
        bool changed = false;
        for (FolderEntry &f : m_live[accountId].folders) {
            if (f.fullName == full && (f.unread != unread || f.total != total)) {
                f.unread = unread;
                f.total = total;
                changed = true;
            }
        }
        if (!changed) {
            return;
        }
    }
    m_countsTimer.start();
}

void MailEngine::patchSearch(const QList<MessageRow> &fresh, const QSet<QString> &gone)
{
    bool removed = false;
    if (!gone.isEmpty()) {
        const qsizetype before = m_searchRows.size();
        m_searchRows.erase(std::remove_if(m_searchRows.begin(), m_searchRows.end(), [&gone](const MessageRow &r) {
            return gone.contains(r.key());
        }), m_searchRows.end());
        removed = m_searchRows.size() != before;
        for (const QString &k : gone) {
            m_searchKeys.remove(k);
        }
    }
    for (const MessageRow &r : fresh) {
        const QString key = r.key();
        if (!m_searchKeys.contains(key)) {
            continue;
        }
        for (MessageRow &shown : m_searchRows) {
            if (shown.key() == key) {
                // A message text hit keeps the snippet it was found by.
                const QString preview = shown.preview;
                shown = r;
                shown.preview = preview;
                const MessageRow copy = shown;
                m_messageModel->updateRow(key, [&copy](MessageRow &row) {
                    row = copy;
                });
                break;
            }
        }
    }
    if (removed) {
        m_messageModel->removeKeys(QStringList(gone.cbegin(), gone.cend()));
    }
}

// Results on show stay as they are while searching: what changes in
// their folders is put right in place (patchSearch), and only a new search
// starts the passes again.
void MailEngine::reloadMessages()
{
    if (searching()) {
        return;
    }
    const int generation = ++m_generation;
    const QList<QPair<QString, QString>> folders = currentFolders();
    const bool outbox = m_folderRole == QLatin1String("outbox");
    const QString outboxAccount = m_folderAccount;
    auto rows = std::make_shared<QList<MessageRow>>();
    m_pendingFolders.clear();
    // The Outbox is files on this PC, read in one go.
    if (outbox) {
        QSet<QString> stuck;
        for (auto it = m_outboxFailures.cbegin(); it != m_outboxFailures.cend(); ++it) {
            if (it.value() >= 3) {
                stuck.insert(it.key());
            }
        }
        runLocal([outboxAccount, rows, stuck]() {
            const QDir dir(outboxDir(outboxAccount));
            for (const QFileInfo &file : dir.entryInfoList({QStringLiteral("*.eml")}, QDir::Files)) {
                CamelMimeMessage *message = camel_mime_message_new();
                CamelStream *stream = camel_stream_fs_new_with_name(file.filePath().toUtf8().constData(), O_RDONLY, 0, nullptr);
                if (stream && camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr)) {
                    MessageRow r;
                    r.accountId = outboxAccount;
                    r.folder = QStringLiteral(".outbox");
                    r.uid = file.fileName();
                    r.to = firstNames(camel_address_format(CAMEL_ADDRESS(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_TO))));
                    r.fromName = r.to;
                    r.draft = true;
                    r.subject = str(camel_mime_message_get_subject(message));
                    const QDateTime sendAt = MailEngine::outboxSendAt(file.fileName());
                    r.date = sendAt.isValid() ? sendAt : file.lastModified();
                    if (stuck.contains(file.filePath())) {
                        r.preview = MailEngine::tr("Couldn't send. Open it to check the addresses, or delete it.");
                    } else if (sendAt.isValid()) {
                        r.preview = MailEngine::tr("Sends %1").arg(Formats::shortDate(sendAt.date()) + QLatin1Char(' ') + Formats::time(sendAt));
                    }
                    rows->append(r);
                }
                g_clear_object(&stream);
                g_object_unref(message);
            }
        }, [this, generation, rows]() {
            if (generation == m_generation) {
                m_messageModel->reset(*rows);
            }
        });
        return;
    }

    // What this PC already has shows straight away; each folder is then
    // read on its own and replaces its rows as soon as it is done.
    showFolderRows();
    for (const auto &[accountId, full] : folders) {
        if (!m_folderRows.contains(accountId + keySep + full)) {
            m_pendingFolders.insert(accountId + keySep + full);
        }
        readFolder(accountId, full, generation);
    }
    // Sent, for the replies in conversations: read once, then kept up to
    // date by its changes like any folder on view.
    for (const auto &[accountId, full] : companionFolders()) {
        if (!m_folderRows.contains(accountId + keySep + full)) {
            readFolder(accountId, full, generation);
        }
    }
    Q_EMIT rowsPendingChanged();
}

void MailEngine::readFolder(const QString &accountId, const QString &full, int generation)
{
    const QString folderKey = accountId + keySep + full;
    auto folderRows = std::make_shared<QList<MessageRow>>();
    auto isInbox = std::make_shared<bool>(false);
    const bool outgoing = isOutgoingFolder(accountId, full);
    // This read takes in every change noted so far.
    m_folderChanges.remove(folderKey);
    ++m_folderBusy[folderKey];
    runLocal([this, accountId, full, folderRows, isInbox, outgoing]() {
        GError *error = nullptr;
        CamelFolder *folder = folderSync(accountId, full, &error);
        g_clear_error(&error);
        if (!folder) {
            return;
        }
        camel_folder_summary_prepare_fetch_all(camel_folder_get_folder_summary(folder), nullptr);
        GPtrArray *uids = camel_folder_get_uids(folder);
        for (guint i = 0; i < uids->len; ++i) {
            CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]));
            if (!mi) {
                continue;
            }
            const guint32 flags = camel_message_info_get_flags(mi);
            if (!(flags & (CAMEL_MESSAGE_DELETED | CAMEL_MESSAGE_JUNK)) || full.contains(QLatin1String("Junk"), Qt::CaseInsensitive)) {
                MessageRow r = rowFrom(accountId, full, mi);
                r.outgoing = outgoing;
                folderRows->append(r);
            }
            g_object_unref(mi);
        }
        camel_folder_free_uids(folder, uids);
        *isInbox = (camel_folder_get_flags(folder) & CAMEL_FOLDER_IS_JUNK) == 0 && full.compare(QLatin1String("INBOX"), Qt::CaseInsensitive) == 0;
    }, [this, generation, accountId, full, folderKey, folderRows, isInbox]() {
        if (--m_folderBusy[folderKey] <= 0) {
            m_folderBusy.remove(folderKey);
        }
        if (m_folderChanges.contains(folderKey)) {
            scheduleReload();
        }
        if (!m_live.contains(accountId)) {
            return;
        }
        if (*isInbox) {
            checkNewMail(accountId, *folderRows);
        }
        m_folderRows.insert(folderKey, *folderRows);
        if (roleOfFolder(accountId, full) == QLatin1String("junk")) {
            applyJunkLists(QStringLiteral("junk"), *folderRows);
        }
        m_correspondentsDirty = true;
        countFolder(accountId, full);
        if (generation == m_generation && !searching()) {
            showFolderRows(folderKey);
        }
        if (m_pendingFolders.remove(folderKey)) {
            Q_EMIT rowsPendingChanged();
        }
    });
}

bool MailEngine::rowsPending() const
{
    if (searching()) {
        return false;
    }
    if (!m_pendingFolders.isEmpty()) {
        return true;
    }
    // Before an account's folders are known there is nothing to read yet,
    // and the list isn't empty, only not there.
    if (m_folderRole == QLatin1String("outbox") || !currentFolders().isEmpty()) {
        return false;
    }
    for (const Account &a : m_store.accounts()) {
        if (m_live.value(a.id).folders.isEmpty() && m_live.value(a.id).problem.isEmpty()) {
            return true;
        }
    }
    return false;
}

// The rows of the folders on view, from each folder's last read, with
// moves still on their way to the server left out and Undo's put back.
void MailEngine::showFolderRows(const QString &freshFolder, const QSet<QString> &freshKeys)
{
    const QList<QPair<QString, QString>> viewed = currentFolders();
    QList<MessageRow> rows;
    for (const auto &[accountId, full] : viewed) {
        rows += m_folderRows.value(accountId + keySep + full);
    }
    // A row already on screen may carry a change made since its folder was
    // last read (marked read, flagged): that copy wins until the folder has
    // been read again. The folder just read is shown as the server has it.
    for (MessageRow &r : rows) {
        const QString key = r.key();
        if ((!freshFolder.isEmpty() && r.accountId + keySep + r.folder == freshFolder) || freshKeys.contains(key)) {
            continue;
        }
        if (const MessageRow *shown = m_messageModel->row(key)) {
            r.unread = shown->unread;
            r.flagged = shown->flagged;
            r.pinned = shown->pinned;
            r.snoozedUntil = shown->snoozedUntil;
        }
    }
    if (!m_pendingGone.isEmpty()) {
        rows.erase(std::remove_if(rows.begin(), rows.end(), [this](const MessageRow &r) {
            return m_pendingGone.contains(r.key());
        }), rows.end());
    }
    for (const MessageRow &r : std::as_const(m_pendingBack)) {
        if (viewed.contains(QPair<QString, QString>{r.accountId, r.folder})) {
            rows.append(r);
        }
    }
    if (m_messageModel->conversations()) {
        for (const auto &[accountId, full] : companionFolders()) {
            const QString fk = accountId + keySep + full;
            for (MessageRow r : m_folderRows.value(fk)) {
                if (!m_pendingGone.contains(r.key())) {
                    r.companion = true;
                    rows.append(r);
                }
            }
        }
        if (!threadRows(rows)) {
            return;
        }
    }
    m_messageModel->reset(rows);
    armSnooze();
}

bool MailEngine::threadRows(QList<MessageRow> &rows)
{
    // Which messages are on view, and what each answers. A change of flags
    // only (the usual case) keeps the conversations worked out last time.
    quint64 signature = quint64(rows.size());
    bool known = false;
    for (MessageRow &r : rows) {
        const QString key = r.key();
        signature = signature * 1099511628211ULL + (quint64(qHash(key)) ^ r.messageId) + quint64(r.references.size());
        const auto it = m_threadOf.constFind(key);
        r.thread = it == m_threadOf.cend() ? 0 : *it;
        known = known || r.thread != 0;
    }
    if (signature == m_threadSignature) {
        return true;
    }
    // One at a time; the one under way shows the rows again when done,
    // which starts the next if they have changed since.
    if (!m_threadBusy) {
        m_threadBusy = true;
        QList<ThreadInput> input;
        input.reserve(rows.size());
        for (const MessageRow &r : std::as_const(rows)) {
            input.append({r.key(), r.messageId, r.references, r.topic, r.reply, r.date.toSecsSinceEpoch(), r.people});
        }
        QSet<uint> own;
        for (const Account &a : m_store.accounts()) {
            for (const QString &from : fromAddresses(a.id)) {
                const qsizetype open = from.indexOf(QLatin1Char('<'));
                const QString address = open >= 0 ? from.mid(open + 1).section(QLatin1Char('>'), 0, 0) : from;
                own.insert(uint(qHash(address.trimmed().toLower())));
            }
        }
        m_threadPool.start([this, input, own, signature]() {
            const QHash<QString, quint64> threads = buildThreads(input, own);
            QMetaObject::invokeMethod(this, [this, threads, signature]() {
                m_threadOf = threads;
                m_threadSignature = signature;
                m_threadBusy = false;
                if (m_messageModel->conversations() && !searching()) {
                    showFolderRows();
                }
            }, Qt::QueuedConnection);
        });
    }
    // The first time a folder is grouped the list waits the few
    // milliseconds that takes rather than showing every message apart and
    // then folding them together; after that new mail shows at once, on
    // its own until its conversation is known.
    return known || rows.isEmpty();
}

void MailEngine::armSnooze()
{
    const QDateTime next = m_messageModel->nextSnoozeEnd();
    if (!next.isValid()) {
        m_snoozeTimer.stop();
        return;
    }
    // A long wait is checked again within the hour, so a clock change or
    // sleep can't leave it late for long.
    const qint64 wait = qBound(qint64(500), QDateTime::currentDateTime().msecsTo(next) + 500, qint64(60 * 60 * 1000));
    m_snoozeTimer.start(int(wait));
}

// A message in the Inbox that wasn't there the last time Mail looked, and
// is unread, gets a notification. The first look after start-up only
// learns what is there.
void MailEngine::checkNewMail(const QString &accountId, const QList<MessageRow> &inboxRows)
{
    if (!m_live.contains(accountId)) {
        return;
    }
    Live &live = m_live[accountId];
    m_lastInbox.insert(accountId, inboxRows);
    QList<MessageRow> arrived;
    QSet<QString> now;
    for (const MessageRow &r : inboxRows) {
        now.insert(r.uid);
        if (live.inboxPrimed && !live.knownInboxUids.contains(r.uid)) {
            arrived.append(r);
        }
    }
    live.knownInboxUids.unite(now);
    live.inboxPrimed = live.connected || live.inboxPrimed;
    applyJunkLists(QStringLiteral("inbox"), inboxRows);
    // Muting comes before the rules and Sweep, which leave those alone.
    if (const QSet<QString> held = holdMuted(accountId, inboxRows); held.isEmpty()) {
        applySweeps(accountId, inboxRows);
    } else {
        arrived.removeIf([&held](const MessageRow &r) {
            return held.contains(r.key());
        });
        QList<MessageRow> rest = inboxRows;
        rest.removeIf([this](const MessageRow &r) {
            return m_mutedBusy.contains(r.key());
        });
        applySweeps(accountId, rest);
    }
    if (!arrived.isEmpty()) {
        takeArrived(accountId, arrived);
    }
}

void MailEngine::takeArrived(const QString &accountId, const QList<MessageRow> &arrived)
{
    // Rules that look inside the message need its text, which Camel searches
    // off the main thread; the rest of the arrival waits for that answer so
    // the rules still run in their order.
    QStringList bodyTexts;
    for (const QVariant &v : std::as_const(m_rules)) {
        const QVariantMap rule = v.toMap();
        if (!rule.value(QStringLiteral("enabled"), true).toBool() || rule.value(QStringLiteral("accountId")).toString() != accountId) {
            continue;
        }
        for (const QVariant &c : rule.value(QStringLiteral("conditions")).toList()) {
            const QVariantMap condition = c.toMap();
            const QString text = condition.value(QStringLiteral("text")).toString().trimmed();
            if (condition.value(QStringLiteral("field")).toString() == QLatin1String("body") && !text.isEmpty() && !bodyTexts.contains(text)) {
                bodyTexts.append(text);
            }
        }
    }
    if (bodyTexts.isEmpty()) {
        processArrived(accountId, arrived);
        return;
    }
    const QString full = arrived.first().folder;
    QStringList uids;
    for (const MessageRow &r : std::as_const(arrived)) {
        uids.append(r.uid);
    }
    auto hits = std::make_shared<QSet<QString>>();
    run([this, accountId, full, uids, bodyTexts, hits]() {
        CamelFolder *folder = folderSync(accountId, full, nullptr);
        if (!folder) {
            return;
        }
        QString uidList;
        for (const QString &uid : uids) {
            uidList += QStringLiteral(" \"") + uid + QLatin1Char('"');
        }
        for (const QString &text : bodyTexts) {
            QString quoted = text;
            quoted.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
            const QByteArray expression = QStringLiteral("(match-all (and (uid%1) (body-contains \"%2\")))").arg(uidList, quoted).toUtf8();
            GPtrArray *found = camel_folder_search_by_expression(folder, expression.constData(), nullptr, nullptr);
            if (!found) {
                continue;
            }
            for (guint i = 0; i < found->len; ++i) {
                hits->insert(str(static_cast<const char *>(found->pdata[i])) + keySep + text);
            }
            camel_folder_search_free(folder, found);
        }
    }, [this, accountId, arrived, hits]() {
        m_bodyHits = *hits;
        processArrived(accountId, arrived);
        m_bodyHits.clear();
    });
}

void MailEngine::processArrived(const QString &accountId, const QList<MessageRow> &arrived)
{
    QSet<QString> handled = applyRules(arrived);
    for (const MessageRow &r : arrived) {
        if (listed(m_blocked, r.fromAddress) && !listed(m_safe, r.fromAddress)) {
            handled.insert(r.key());
        }
    }
    sendAutoReplies(accountId, arrived, handled);
    QList<MessageRow> notify;
    for (const MessageRow &r : arrived) {
        if (r.unread && !handled.contains(r.key()) && r.date > QDateTime::currentDateTime().addDays(-1)
            && !FocusedInbox::instance()->holdsBack(r)) {
            notify.append(r);
        }
    }
    if (notify.size() <= 3) {
        for (const MessageRow &r : std::as_const(notify)) {
            Q_EMIT newMail(r.key(), r.fromName, r.subject, r.preview);
        }
        return;
    }
    // A pile at once (after the PC wakes, say) is one notification, as
    // Outlook gives, rather than one each.
    std::sort(notify.begin(), notify.end(), [](const MessageRow &a, const MessageRow &b) {
        return a.date > b.date;
    });
    QStringList senders;
    for (const MessageRow &r : std::as_const(notify)) {
        const QString name = r.fromName.isEmpty() ? r.fromAddress : r.fromName;
        if (!name.isEmpty() && !senders.contains(name)) {
            senders.append(name);
        }
    }
    Q_EMIT newMailGroup(notify.first().key(), int(notify.size()), senders.join(QStringLiteral(", ")));
}

QString MailEngine::defaultAccount() const
{
    const QString id = QSettings().value(QStringLiteral("mail/defaultAccount")).toString();
    if (m_store.find(id)) {
        return id;
    }
    return m_store.accounts().isEmpty() ? QString() : m_store.accounts().first().id;
}

void MailEngine::setDefaultAccount(const QString &id)
{
    if (!m_store.find(id) || id == defaultAccount()) {
        return;
    }
    QSettings().setValue(QStringLiteral("mail/defaultAccount"), id);
    Q_EMIT accountsChanged();
}

// Every minute: the accounts whose "Check for new mail" time has come. One
// that gets mail as it arrives still has its other folders looked at every
// five minutes; one set to "only when I check" waits for F5.
void MailEngine::pollDue()
{
    const QDateTime now = QDateTime::currentDateTime();
    for (const Account &a : m_store.accounts()) {
        const int every = a.checkEvery == 0 ? 5 : a.checkEvery;
        if (a.checkEvery < 0) {
            continue;
        }
        const QDateTime last = m_lastCheck.value(a.id);
        if (!last.isValid() || last.addSecs(every * 60 - 5) <= now) {
            refreshAccount(a.id);
        }
    }
}

void MailEngine::refresh()
{
    for (const Account &a : m_store.accounts()) {
        refreshAccount(a.id);
    }
}

void MailEngine::refreshAccount(const QString &id)
{
    if (!m_online) {
        return;
    }
    m_lastCheck.insert(id, QDateTime::currentDateTime());
    for (auto it = m_live.cbegin(); it != m_live.cend(); ++it) {
        if (it.key() != id) {
            continue;
        }
        if (!it->connected) {
            if (!Session::instance().password(it.key()).isEmpty()) {
                connectAccount(it.key());
            }
            continue;
        }
        CamelStore *store = it->store;
        g_object_ref(store);
        if (m_syncing++ == 0) {
            m_syncHold.start();
            Q_EMIT syncingChanged();
        }
        auto problem = std::make_shared<QString>();
        auto kind = std::make_shared<QString>();
        const int servers = it->servers;
        const Account *account = m_store.find(id);
        const ConnectionCheck::Server server = account ? incomingOf(*account) : ConnectionCheck::Server();
        run(
            [store, server, problem, kind]() {
                // Asks for each folder's counts; Camel fetches new mail for the
                // folders it has open.
                GError *error = nullptr;
                CamelFolderInfo *fi = camel_store_get_folder_info_sync(store, nullptr,
                                                                       CamelStoreGetFolderInfoFlags(CAMEL_STORE_FOLDER_INFO_RECURSIVE | CAMEL_STORE_FOLDER_INFO_REFRESH),
                                                                       nullptr, &error);
                if (fi) {
                    camel_folder_info_free(fi);
                }
                if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                    const bool auth = error->domain == CAMEL_SERVICE_ERROR && error->code == CAMEL_SERVICE_ERROR_CANT_AUTHENTICATE;
                    *problem = auth ? plainError(error, {}) : serverError(server, error, tr("Couldn't reach your email provider."));
                    *kind = auth ? QStringLiteral("password") : QStringLiteral("unreachable");
                    qCWarning(mailLog) << "refresh failed:" << error->message;
                }
                g_clear_error(&error);
                g_object_unref(store);
            },
            [this, id, servers, problem, kind]() {
                if (--m_syncing == 0) {
                    Q_EMIT syncingChanged();
                }
                if (!m_live.contains(id) || m_live[id].servers != servers) {
                    return;
                }
                if (problem->isEmpty()) {
                    refreshWorked(id);
                    // The counts of folders not open, which the refresh
                    // just brought up to date.
                    listFolders(id);
                } else {
                    refreshFailed(id, *kind, *problem);
                }
            });
    }
    for (const auto &[account, full] : currentFolders()) {
        const QString a = account;
        const QString f = full;
        run([this, a, f]() {
            if (CamelFolder *folder = folderSync(a, f, nullptr)) {
                camel_folder_refresh_info_sync(folder, nullptr, nullptr);
            }
        });
    }
    sendOutbox();
}

void MailEngine::refreshWorked(const QString &id)
{
    m_refreshFailures.remove(id);
    if (m_live.value(id).problemKind == QLatin1String("unreachable")) {
        setProblem(id, {}, {});
    }
    m_lastUpdated = QDateTime::currentDateTime();
    Q_EMIT lastUpdatedChanged();
}

void MailEngine::refreshFailed(const QString &id, const QString &kind, const QString &text)
{
    const int failures = ++m_refreshFailures[id];
    if (failures == 1) {
        QTimer::singleShot(30 * 1000, this, [this, id]() {
            if (m_refreshFailures.value(id) > 0) {
                refreshAccount(id);
            }
        });
        return;
    }
    setProblem(id, kind, kind == QLatin1String("password") ? tr("The password wasn't accepted. Sign in again to keep getting mail.") : text);
}

void MailEngine::onPrepareForSleep(bool sleeping)
{
    if (!sleeping) {
        // A moment for the network to come back first.
        QTimer::singleShot(3000, this, &MailEngine::wake);
    }
}

void MailEngine::wake()
{
    if (!m_online) {
        // setOnline reconnects every account when the network returns.
        return;
    }
    for (auto it = m_live.begin(); it != m_live.end(); ++it) {
        const QString id = it.key();
        if (!it->connected || Session::instance().password(id).isEmpty()) {
            continue;
        }
        {
            QMutexLocker lock(&m_folderLock);
            it->connected = false;
        }
        CamelService *service = CAMEL_SERVICE(it->store);
        g_object_ref(service);
        // The old connection may be half dead after sleep; a clean one is
        // quicker than waiting for it to time out.
        run([service]() {
            camel_service_disconnect_sync(service, FALSE, nullptr, nullptr);
            g_object_unref(service);
        }, [this, id]() {
            connectAccount(id);
        });
    }
}

void MailEngine::refreshIfStale(int seconds)
{
    const QDateTime now = QDateTime::currentDateTime();
    for (const Account &a : m_store.accounts()) {
        const QDateTime last = m_lastCheck.value(a.id);
        if (a.checkEvery >= 0 && last.isValid() && last.secsTo(now) > seconds) {
            refreshAccount(a.id);
        }
    }
}

bool MailEngine::splitKey(const QString &key, QString *accountId, QString *folder, QString *uid)
{
    const QStringList parts = key.split(keySep);
    if (parts.size() != 3) {
        return false;
    }
    *accountId = parts[0];
    *folder = parts[1];
    *uid = parts[2];
    return true;
}

QString MailEngine::accountForKey(const QString &key) const
{
    return key.section(keySep, 0, 0);
}

void MailEngine::setFlags(const QString &key, guint32 mask, guint32 set)
{
    QString accountId, full, uid;
    if (!splitKey(key, &accountId, &full, &uid)) {
        return;
    }
    run([this, accountId, full, uid, mask, set]() {
        CamelFolder *folder = folderSync(accountId, full, nullptr);
        if (!folder) {
            return;
        }
        camel_folder_set_message_flags(folder, uid.toUtf8().constData(), mask, set);
        // Sent to the server now if online, or the next time it is.
        camel_folder_synchronize_sync(folder, FALSE, nullptr, nullptr);
    });
}

void MailEngine::setRead(const QString &key, bool read)
{
    m_messageModel->updateRow(key, [read](MessageRow &r) {
        r.unread = !read;
    });
    setFlags(key, CAMEL_MESSAGE_SEEN, read ? CAMEL_MESSAGE_SEEN : 0);
}

void MailEngine::toggleRead(const QString &key)
{
    if (const MessageRow *r = m_messageModel->row(key)) {
        const int shown = m_messageModel->indexOf(key);
        setReadKeys({key}, shown >= 0 ? m_messageModel->unreadAt(shown) : r->unread);
    }
}

void MailEngine::toggleFlag(const QString &key)
{
    if (const MessageRow *r = m_messageModel->row(key)) {
        const int shown = m_messageModel->indexOf(key);
        setFlaggedKeys({key}, !(shown >= 0 ? m_messageModel->flaggedAt(shown) : r->flagged));
    }
}

void MailEngine::togglePin(const QString &key)
{
    QString accountId, full, uid;
    const MessageRow *r = m_messageModel->row(key);
    if (!r || !splitKey(key, &accountId, &full, &uid)) {
        return;
    }
    const bool pin = !r->pinned;
    m_messageModel->updateRow(key, [pin](MessageRow &r) {
        r.pinned = pin;
    });
    run([this, accountId, full, uid, pin]() {
        if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
            if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                camel_message_info_set_user_flag(mi, "wildos-pinned", pin);
                g_object_unref(mi);
            }
        }
    });
}

void MailEngine::setCategory(const QStringList &keys, const QString &name, bool on)
{
    const QString keyword = MessageModel::keywordFor(name);
    for (const QString &key : keys) {
        QString accountId, full, uid;
        if (!splitKey(key, &accountId, &full, &uid)) {
            continue;
        }
        m_messageModel->updateRow(key, [keyword, on](MessageRow &r) {
            r.keywords.removeAll(keyword);
            if (on) {
                r.keywords.append(keyword);
            }
        });
        // An IMAP keyword, so the category follows the message to any app
        // and PC that keeps the server's keywords.
        run([this, accountId, full, uid, keyword, on]() {
            if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                    camel_message_info_set_user_flag(mi, keyword.toUtf8().constData(), on);
                    g_object_unref(mi);
                }
                camel_folder_synchronize_sync(folder, FALSE, nullptr, nullptr);
            }
        });
    }
}

void MailEngine::snooze(const QString &key, const QDateTime &until)
{
    QString accountId, full, uid;
    if (!splitKey(key, &accountId, &full, &uid)) {
        return;
    }
    const QString next = afterRemoving(key);
    const QByteArray when = until.toString(Qt::ISODate).toUtf8();
    run([this, accountId, full, uid, when]() {
        if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
            if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                camel_message_info_set_user_tag(mi, "wildos-snooze", when.constData());
                // It comes back unread.
                camel_message_info_set_flags(mi, CAMEL_MESSAGE_SEEN, 0);
                g_object_unref(mi);
            }
        }
    }, [this]() {
        reloadMessages();
    });
    select(next);
}

// Moves happen in the list at once; the server is told in the background.
// What was moved is remembered so Undo can put it back.
void MailEngine::transfer(const QStringList &keys, const QString &targetRole, const QString &targetFullName, bool junkFlag, bool forGood)
{
    struct Item {
        QString accountId, full, uid, target;
        bool permanent = false;
    };
    QList<Item> items;
    for (const QString &key : keys) {
        Item item;
        if (!splitKey(key, &item.accountId, &item.full, &item.uid) || item.full == QLatin1String(".outbox")) {
            continue;
        }
        item.target = targetFullName.isEmpty() ? roleFullName(item.accountId, targetRole) : targetFullName;
        item.permanent = forGood || (targetRole == QLatin1String("trash") && (item.target.isEmpty() || item.target == item.full));
        if (item.target.isEmpty() && targetRole == QLatin1String("archive")) {
            // No Archive folder on this server yet: make one, as Outlook does.
            item.target = QStringLiteral("Archive");
        }
        if (item.target.isEmpty() && !item.permanent) {
            Q_EMIT notice(tr("This account has no folder for that."));
            return;
        }
        if (!item.permanent && item.target == item.full) {
            continue;
        }
        items.append(item);
    }
    if (items.isEmpty()) {
        return;
    }

    QStringList moved;
    for (const Item &item : items) {
        moved << item.accountId + keySep + item.full + keySep + item.uid;
    }
    const QSet<QString> movedSet(moved.cbegin(), moved.cend());
    // The selection moves on to the next message left in the list.
    QString next;
    const QString after = QSettings().value(QStringLiteral("mail/afterRemove"), QStringLiteral("next")).toString();
    if (after != QLatin1String("list")) {
        for (const QString &key : std::as_const(moved)) {
            const QString candidate = m_messageModel->neighbour(key, after == QLatin1String("previous"));
            // A conversation's messages that aren't shown as rows have no
            // neighbour.
            if (!candidate.isEmpty() && !movedSet.contains(candidate)) {
                next = candidate;
            }
        }
    }
    QList<MessageRow> movedRows;
    for (const QString &key : std::as_const(moved)) {
        if (const MessageRow *r = m_messageModel->row(key)) {
            movedRows.append(*r);
        }
    }
    m_messageModel->removeKeys(moved);
    for (const QString &key : std::as_const(moved)) {
        m_pendingGone.insert(key);
    }
    QSet<QString> touchedFolders;
    for (const Item &item : std::as_const(items)) {
        touchedFolders.insert(item.accountId + keySep + item.full);
    }
    for (const QString &fk : std::as_const(touchedFolders)) {
        if (auto cached = m_folderRows.find(fk); cached != m_folderRows.end()) {
            cached->erase(std::remove_if(cached->begin(), cached->end(), [&movedSet](const MessageRow &r) {
                return movedSet.contains(r.key());
            }), cached->end());
        }
    }
    if (searching()) {
        m_searchRows.erase(std::remove_if(m_searchRows.begin(), m_searchRows.end(), [&movedSet](const MessageRow &r) {
            return movedSet.contains(r.key());
        }), m_searchRows.end());
        m_searchKeys.subtract(movedSet);
    }
    const bool quiet = m_quiet;
    int undoId = 0;

    // Muting from the menu may take none of what is being read.
    if (!quiet && (m_muteToUndo.isEmpty() || movedSet.contains(m_selected))) {
        select(next);
    }

    const int count = items.size();
    const bool permanentAll = std::all_of(items.cbegin(), items.cend(), [](const Item &i) {
        return i.permanent;
    });
    const QString what = count == 1 ? tr("1 message") : tr("%1 messages").arg(count);
    const QString label = !m_muteToUndo.isEmpty()               ? tr("Conversation muted")
        : permanentAll                                          ? tr("Deleted %1 for good").arg(what)
        : targetRole == QLatin1String("archive")                ? tr("Archived %1").arg(what)
        : targetRole == QLatin1String("trash")                  ? tr("Deleted %1").arg(what)
        : targetRole == QLatin1String("junk")                   ? tr("Moved %1 to Junk email").arg(what)
        : targetRole == QLatin1String("inbox")                  ? tr("Moved %1 to the Inbox").arg(what)
                                                                : tr("Moved %1").arg(what);
    if (quiet) {
        // A rule's work: nothing to announce or undo.
    } else if (permanentAll) {
        Q_EMIT notice(label);
    } else {
        UndoBatch batch;
        batch.id = undoId = m_nextUndoId++;
        batch.rows = movedRows;
        batch.muted = m_muteToUndo;
        m_undoStack.append(batch);
        while (m_undoStack.size() > 10) {
            m_undoStack.removeFirst();
        }
        Q_EMIT undoChanged();
        Q_EMIT undoable(label);
    }

    auto error = std::make_shared<QString>();
    auto done = std::make_shared<QList<Moved>>();
    run([this, items, junkFlag, error, done]() {
        // One server request per folder, not one per message.
        QMap<QPair<QString, QString>, QList<Item>> groups;
        for (const Item &item : items) {
            groups[{item.accountId, item.full}].append(item);
        }
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
            GError *gerror = nullptr;
            const QString accountId = it.key().first;
            CamelFolder *source = folderSync(accountId, it.key().second, &gerror);
            if (!source) {
                *error = plainError(gerror, tr("Those messages couldn't be moved. Try again in a moment."));
                g_clear_error(&gerror);
                continue;
            }
            QMap<QString, QList<Item>> byTarget;
            for (const Item &item : it.value()) {
                if (item.permanent) {
                    camel_folder_set_message_flags(source, item.uid.toUtf8().constData(), CAMEL_MESSAGE_DELETED | CAMEL_MESSAGE_SEEN,
                                                   CAMEL_MESSAGE_DELETED | CAMEL_MESSAGE_SEEN);
                } else {
                    byTarget[item.target].append(item);
                }
            }
            for (auto t = byTarget.cbegin(); t != byTarget.cend(); ++t) {
                CamelFolder *dest = folderSync(accountId, t.key(), &gerror);
                if (!dest && t.key() == QLatin1String("Archive")) {
                    g_clear_error(&gerror);
                    if (CamelFolderInfo *fi = camel_store_create_folder_sync(camel_folder_get_parent_store(source), nullptr, "Archive", nullptr, &gerror)) {
                        camel_folder_info_free(fi);
                        dest = folderSync(accountId, t.key(), &gerror);
                    }
                }
                if (!dest) {
                    *error = plainError(gerror, tr("Those messages couldn't be moved. Try again in a moment."));
                    g_clear_error(&gerror);
                    continue;
                }
                GPtrArray *uids = g_ptr_array_new();
                QList<QByteArray> keep;
                for (const Item &item : t.value()) {
                    keep << item.uid.toUtf8();
                }
                for (QByteArray &u : keep) {
                    camel_folder_set_message_flags(source, u.constData(), CAMEL_MESSAGE_JUNK | CAMEL_MESSAGE_NOTJUNK, junkFlag ? CAMEL_MESSAGE_JUNK : 0);
                    g_ptr_array_add(uids, u.data());
                }
                QList<quint64> messageIds;
                for (const QByteArray &u : std::as_const(keep)) {
                    CamelMessageInfo *mi = camel_folder_get_message_info(source, u.constData());
                    messageIds << (mi ? camel_message_info_get_message_id(mi) : 0);
                    g_clear_object(&mi);
                }
                GPtrArray *newUids = nullptr;
                if (!camel_folder_transfer_messages_to_sync(source, uids, dest, TRUE, &newUids, nullptr, &gerror)) {
                    *error = plainError(gerror, tr("Those messages couldn't be moved. Try again in a moment."));
                    g_clear_error(&gerror);
                } else {
                    // Camel doesn't read the new uids from a server that has
                    // the MOVE command: Undo then goes by Message-ID.
                    for (guint i = 0; i < uids->len; ++i) {
                        const char *n = newUids && i < newUids->len ? static_cast<const char *>(newUids->pdata[i]) : nullptr;
                        if ((n && *n) || messageIds.at(i) != 0) {
                            done->append({accountId, it.key().second, t.key(), QString::fromUtf8(n), messageIds.at(i)});
                        }
                    }
                }
                if (newUids) {
                    g_ptr_array_set_free_func(newUids, g_free);
                    g_ptr_array_free(newUids, TRUE);
                }
                g_ptr_array_free(uids, TRUE);
            }
            camel_folder_synchronize_sync(source, TRUE, nullptr, nullptr);
        }
    }, [this, error, done, moved, quiet, undoId]() {
        for (const QString &key : moved) {
            m_pendingGone.remove(key);
        }
        if (!error->isEmpty()) {
            Q_EMIT notice(*error);
        }
        if (quiet || undoId == 0) {
            reloadMessages();
            return;
        }
        for (UndoBatch &b : m_undoStack) {
            if (b.id == undoId) {
                b.moved = *done;
                b.done = true;
            }
        }
        // Undone while the server was still moving it: now it can go back.
        for (int i = 0; i < m_undoing.size(); ++i) {
            if (m_undoing[i].id == undoId) {
                UndoBatch b = m_undoing.takeAt(i);
                b.moved = *done;
                moveBack(b);
                break;
            }
        }
        reloadMessages();
    });
}

void MailEngine::offerUndo()
{
    UndoBatch batch;
    batch.id = m_nextUndoId++;
    batch.muted = m_muteToUndo;
    batch.done = true;
    m_undoStack.append(batch);
    while (m_undoStack.size() > 10) {
        m_undoStack.removeFirst();
    }
    Q_EMIT undoChanged();
    Q_EMIT undoable(tr("Conversation muted"));
}

void MailEngine::undo()
{
    if (m_undoStack.isEmpty()) {
        return;
    }
    UndoBatch batch = m_undoStack.takeLast();
    Q_EMIT undoChanged();
    if (!batch.muted.isEmpty()) {
        unmute(batch.muted);
        if (batch.done && batch.moved.isEmpty()) {
            return;
        }
    }
    // On screen again straight away.
    for (const MessageRow &r : std::as_const(batch.rows)) {
        m_pendingBack.insert(r.key(), r);
        m_pendingGone.remove(r.key());
    }
    if (searching()) {
        for (const MessageRow &r : std::as_const(batch.rows)) {
            if (!m_searchKeys.contains(r.key())) {
                m_searchKeys.insert(r.key());
                m_searchRows.append(r);
            }
        }
        m_messageModel->reset(m_searchRows);
    } else {
        reloadMessages();
    }
    if (batch.done) {
        moveBack(batch);
    } else {
        m_undoing.append(batch);
    }
}

// The message with this Message-ID added to a folder last: a message just
// moved there is among the newest.
static QByteArray newestWithId(CamelFolder *folder, quint64 messageId)
{
    GPtrArray *uids = camel_folder_get_uids(folder);
    QList<QByteArray> all;
    for (guint i = 0; uids && i < uids->len; ++i) {
        all << QByteArray(static_cast<const char *>(uids->pdata[i]));
    }
    if (uids) {
        camel_folder_free_uids(folder, uids);
    }
    std::sort(all.begin(), all.end(), [](const QByteArray &a, const QByteArray &b) {
        return a.toULongLong() > b.toULongLong();
    });
    for (const QByteArray &uid : all.first(qMin(all.size(), 1000))) {
        CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.constData());
        const bool same = mi && camel_message_info_get_message_id(mi) == messageId && !(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED);
        g_clear_object(&mi);
        if (same) {
            return uid;
        }
    }
    return {};
}

void MailEngine::moveBack(const UndoBatch &batch)
{
    const QList<Moved> moves = batch.moved;
    QStringList keys;
    for (const MessageRow &r : batch.rows) {
        keys.append(r.key());
    }
    auto error = std::make_shared<QString>();
    run([this, moves, error]() {
        for (const Moved &m : moves) {
            GError *gerror = nullptr;
            CamelFolder *from = folderSync(m.accountId, m.to, &gerror);
            CamelFolder *back = from ? folderSync(m.accountId, m.from, &gerror) : nullptr;
            if (!from || !back) {
                *error = plainError(gerror, tr("That couldn't be put back. Try again in a moment."));
                g_clear_error(&gerror);
                continue;
            }
            camel_folder_refresh_info_sync(from, nullptr, nullptr);
            GPtrArray *uids = g_ptr_array_new();
            const QByteArray u = m.uid.isEmpty() ? newestWithId(from, m.messageId) : m.uid.toUtf8();
            if (u.isEmpty()) {
                g_ptr_array_free(uids, TRUE);
                *error = tr("That couldn't be put back. Try again in a moment.");
                continue;
            }
            g_ptr_array_add(uids, const_cast<char *>(u.constData()));
            camel_folder_set_message_flags(from, u.constData(), CAMEL_MESSAGE_JUNK, 0);
            if (!camel_folder_transfer_messages_to_sync(from, uids, back, TRUE, nullptr, nullptr, &gerror)) {
                *error = plainError(gerror, tr("That couldn't be put back. Try again in a moment."));
                g_clear_error(&gerror);
            }
            g_ptr_array_free(uids, TRUE);
            camel_folder_synchronize_sync(from, TRUE, nullptr, nullptr);
        }
    }, [this, error, keys]() {
        for (const QString &key : keys) {
            m_pendingBack.remove(key);
        }
        if (!error->isEmpty()) {
            Q_EMIT notice(*error);
        }
        reloadMessages();
    });
}

void MailEngine::remove(const QString &key)
{
    removeKeys({key});
}

void MailEngine::archive(const QString &key)
{
    archiveKeys({key});
}

void MailEngine::reportJunk(const QString &key)
{
    junkKeys({key});
}

void MailEngine::notJunk(const QString &key)
{
    transfer(m_messageModel->conversationKeys({key}), QStringLiteral("inbox"), {}, false);
}

void MailEngine::moveTo(const QString &key, const QString &fullName)
{
    moveKeys({key}, fullName);
}

// A conversation's row takes every message of it in the folders on view
// along (conversationKeys).
void MailEngine::removeKeys(const QStringList &keys)
{
    transfer(m_messageModel->conversationKeys(keys), QStringLiteral("trash"), {}, false);
}

void MailEngine::deleteKeysForGood(const QStringList &keys)
{
    transfer(m_messageModel->conversationKeys(keys), QStringLiteral("trash"), {}, false, true);
}

void MailEngine::archiveKeys(const QStringList &keys)
{
    transfer(m_messageModel->conversationKeys(keys), QStringLiteral("archive"), {}, false);
}

void MailEngine::junkKeys(const QStringList &keys)
{
    transfer(m_messageModel->conversationKeys(keys), QStringLiteral("junk"), {}, true);
}

void MailEngine::moveKeys(const QStringList &keys, const QString &fullName)
{
    transfer(m_messageModel->conversationKeys(keys), QStringLiteral("folder"), fullName, false);
}

void MailEngine::setReadKeys(const QStringList &keys, bool read)
{
    for (const QString &key : m_messageModel->conversationKeys(keys)) {
        setRead(key, read);
    }
}

void MailEngine::setFlaggedKeys(const QStringList &keys, bool flagged)
{
    // Flagging a conversation flags its newest message and clearing it
    // clears them all, as in Outlook.
    QStringList targets;
    for (const QString &key : keys) {
        const QStringList all = m_messageModel->conversationKeys({key});
        if (flagged && !all.isEmpty()) {
            targets.append(all.first());
        } else {
            targets += all;
        }
    }
    for (const QString &key : std::as_const(targets)) {
        m_messageModel->updateRow(key, [flagged](MessageRow &r) {
            r.flagged = flagged;
        });
        setFlags(key, CAMEL_MESSAGE_FLAGGED, flagged ? CAMEL_MESSAGE_FLAGGED : 0);
    }
}

void MailEngine::toggleSelect(const QString &key)
{
    if (m_selection.contains(key)) {
        m_selection.removeAll(key);
        if (m_selected == key) {
            m_selected = m_selection.isEmpty() ? QString() : m_selection.last();
        }
    } else {
        m_selection.append(key);
        m_selected = key;
    }
    m_anchor = key;
    Q_EMIT selectedChanged();
}

void MailEngine::extendSelect(const QString &key)
{
    const int from = m_messageModel->indexOf(m_anchor.isEmpty() ? m_selected : m_anchor);
    const int to = m_messageModel->indexOf(key);
    if (from < 0 || to < 0) {
        select(key);
        return;
    }
    m_selection.clear();
    for (int i = qMin(from, to); i <= qMax(from, to); ++i) {
        m_selection.append(m_messageModel->keyAt(i));
    }
    m_selected = key;
    Q_EMIT selectedChanged();
}

void MailEngine::selectAll()
{
    m_selection.clear();
    for (int i = 0; i < m_messageModel->rowCount(); ++i) {
        m_selection.append(m_messageModel->keyAt(i));
    }
    Q_EMIT selectedChanged();
}

void MailEngine::markFolderRead(const QString &accountId, const QString &fullName)
{
    run([this, accountId, fullName]() {
        CamelFolder *folder = folderSync(accountId, fullName, nullptr);
        if (!folder) {
            return;
        }
        GPtrArray *uids = camel_folder_get_uids(folder);
        camel_folder_freeze(folder);
        for (guint i = 0; i < uids->len; ++i) {
            camel_folder_set_message_flags(folder, static_cast<const char *>(uids->pdata[i]), CAMEL_MESSAGE_SEEN, CAMEL_MESSAGE_SEEN);
        }
        camel_folder_thaw(folder);
        camel_folder_free_uids(folder, uids);
        camel_folder_synchronize_sync(folder, FALSE, nullptr, nullptr);
    }, [this]() {
        reloadMessages();
    });
}

void MailEngine::renameFolder(const QString &accountId, const QString &fullName, const QString &name)
{
    if (!m_live.contains(accountId) || name.trimmed().isEmpty() || name.contains(QLatin1Char('/'))) {
        return;
    }
    const int slash = fullName.lastIndexOf(QLatin1Char('/'));
    renameFolderTo(accountId, fullName, (slash >= 0 ? fullName.left(slash + 1) : QString()) + name.trimmed(),
                   tr("The folder couldn't be renamed. Try again in a moment."));
}

void MailEngine::moveFolder(const QString &accountId, const QString &fullName, const QString &newParent)
{
    // Into itself or one of its own subfolders would lose it.
    if (!m_live.contains(accountId) || newParent == fullName || newParent.startsWith(fullName + QLatin1Char('/'))) {
        return;
    }
    const QString leaf = fullName.mid(fullName.lastIndexOf(QLatin1Char('/')) + 1);
    const QString target = newParent.isEmpty() ? leaf : newParent + QLatin1Char('/') + leaf;
    if (target != fullName) {
        renameFolderTo(accountId, fullName, target, tr("The folder couldn't be moved. Try again in a moment."));
    }
}

void MailEngine::renameFolderTo(const QString &accountId, const QString &fullName, const QString &target, const QString &failText)
{
    CamelStore *store = m_live[accountId].store;
    g_object_ref(store);
    auto error = std::make_shared<QString>();
    run([this, store, accountId, fullName, target, error, failText]() {
        {
            // Camel's open folder goes with the old name.
            QMutexLocker lock(&m_folderLock);
            if (CamelFolder *f = m_folderCache.take(accountId + keySep + fullName)) {
                m_watched.remove(f);
                g_object_unref(f);
            }
        }
        GError *gerror = nullptr;
        if (!camel_store_rename_folder_sync(store, fullName.toUtf8().constData(), target.toUtf8().constData(), nullptr, &gerror)) {
            *error = plainError(gerror, failText);
            g_clear_error(&gerror);
        }
        g_object_unref(store);
    }, [this, accountId, fullName, target, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(*error);
        } else {
            m_saved.folderRenamed(accountId, fullName, target, folderLabel(accountId, target));
            if (m_folderAccount == accountId && m_folderFullName == fullName) {
                openFolder(accountId, target);
            }
        }
        listFolders(accountId);
    });
}

void MailEngine::deleteFolder(const QString &accountId, const QString &fullName)
{
    if (!m_live.contains(accountId)) {
        return;
    }
    CamelStore *store = m_live[accountId].store;
    g_object_ref(store);
    auto error = std::make_shared<QString>();
    run([this, store, accountId, fullName, error]() {
        {
            QMutexLocker lock(&m_folderLock);
            if (CamelFolder *f = m_folderCache.take(accountId + keySep + fullName)) {
                m_watched.remove(f);
                g_object_unref(f);
            }
        }
        GError *gerror = nullptr;
        if (!camel_store_delete_folder_sync(store, fullName.toUtf8().constData(), nullptr, &gerror)) {
            *error = plainError(gerror, tr("The folder couldn't be deleted. Try again in a moment."));
            g_clear_error(&gerror);
        }
        g_object_unref(store);
    }, [this, accountId, fullName, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(*error);
        } else if (m_folderAccount == accountId && m_folderFullName == fullName) {
            openFolder({}, QStringLiteral("inbox"));
        }
        listFolders(accountId);
    });
}

// Deleted items and Junk email: everything in them goes for good.
void MailEngine::emptyFolder(const QString &accountId, const QString &fullName)
{
    if (m_folderAccount == accountId && m_folderFullName == fullName) {
        m_messageModel->reset({});
    }
    run([this, accountId, fullName]() {
        CamelFolder *folder = folderSync(accountId, fullName, nullptr);
        if (!folder) {
            return;
        }
        GPtrArray *uids = camel_folder_get_uids(folder);
        camel_folder_freeze(folder);
        for (guint i = 0; i < uids->len; ++i) {
            camel_folder_set_message_flags(folder, static_cast<const char *>(uids->pdata[i]), CAMEL_MESSAGE_DELETED, CAMEL_MESSAGE_DELETED);
        }
        camel_folder_thaw(folder);
        camel_folder_free_uids(folder, uids);
        camel_folder_synchronize_sync(folder, TRUE, nullptr, nullptr);
    }, [this]() {
        Q_EMIT notice(tr("Emptied"));
        reloadMessages();
    });
}

QVariantList MailEngine::moveTargets(const QString &accountId) const
{
    QVariantList list;
    for (const FolderEntry &f : m_live.value(accountId).folders) {
        list.append(QVariantMap{{QStringLiteral("fullName"), f.fullName},
                                {QStringLiteral("name"), f.displayName},
                                {QStringLiteral("role"), f.role},
                                {QStringLiteral("depth"), f.depth}});
    }
    return list;
}

void MailEngine::createFolder(const QString &accountId, const QString &name, const QString &parentFullName)
{
    if (!m_live.contains(accountId) || name.trimmed().isEmpty()) {
        return;
    }
    CamelStore *store = m_live[accountId].store;
    g_object_ref(store);
    auto error = std::make_shared<QString>();
    const QByteArray n = name.trimmed().toUtf8();
    const QByteArray parent = parentFullName.toUtf8();
    run([store, n, parent, error]() {
        GError *gerror = nullptr;
        if (CamelFolderInfo *fi = camel_store_create_folder_sync(store, parent.isEmpty() ? nullptr : parent.constData(), n.constData(), nullptr, &gerror)) {
            camel_folder_info_free(fi);
        } else {
            *error = plainError(gerror, tr("The folder couldn't be created. Try again in a moment."));
            g_clear_error(&gerror);
        }
        g_object_unref(store);
    }, [this, accountId, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(*error);
        }
        listFolders(accountId);
    });
}

// Searches the summaries kept on this PC: sender, recipients and subject.
// Camel would send a body search to the server, so Mail doesn't ask for
// one; nothing typed here leaves the PC.
namespace
{
QByteArray searchQuoted(const QString &text)
{
    QByteArray escaped = text.toUtf8();
    escaped.replace("\\", "\\\\").replace("\"", "\\\"");
    return "\"" + escaped + "\"";
}

QByteArray headerMatch(const QString &query)
{
    const QByteArray q = searchQuoted(query);
    return "(or (header-contains \"subject\" " + q + ") (header-contains \"from\" " + q + ") (header-contains \"to\" " + q
        + ") (header-contains \"cc\" " + q + "))";
}

struct Candidate {
    QString accountId;
    QString folder;
    QString uid;
    qint64 date = 0;
};
}

QList<QPair<QString, QString>> MailEngine::searchFolderList(const QVariantMap &options) const
{
    const QString only = options.value(QStringLiteral("folder")).toString();
    if (!only.isEmpty()) {
        const qsizetype sep = only.indexOf(keySep);
        if (sep > 0) {
            return {{only.left(sep), only.mid(sep + 1)}};
        }
    }
    const QString scope = options.value(QStringLiteral("scope"), QStringLiteral("all")).toString();
    if (scope == QLatin1String("current")) {
        return currentFolders();
    }
    const bool bins = options.value(QStringLiteral("includeDeleted")).toBool();
    QList<QPair<QString, QString>> folders;
    for (const Account &a : m_store.accounts()) {
        for (const FolderEntry &f : m_live.value(a.id).folders) {
            if (scope == QLatin1String("inbox") || scope == QLatin1String("sent") || scope == QLatin1String("drafts")) {
                if (f.role == scope) {
                    folders.append({a.id, f.fullName});
                }
            } else if (bins || (f.role != QLatin1String("trash") && f.role != QLatin1String("junk"))) {
                folders.append({a.id, f.fullName});
            }
        }
    }
    return folders;
}

QByteArray MailEngine::searchRefiners(const QVariantMap &options) const
{
    QByteArrayList parts;
    const QString from = options.value(QStringLiteral("from")).toString();
    if (!from.isEmpty()) {
        parts << "(header-contains \"from\" " + searchQuoted(from) + ")";
    }
    const QString date = options.value(QStringLiteral("date")).toString();
    const QDate today = QDate::currentDate();
    QDate since;
    QDate until;
    if (date == QLatin1String("week")) {
        // From the first day of the regional format's week, as Calendar
        // starts it.
        since = today.addDays(-((today.dayOfWeek() - int(RegionLocale::time().firstDayOfWeek()) + 7) % 7));
    } else if (date == QLatin1String("month")) {
        since = QDate(today.year(), today.month(), 1);
    } else if (date == QLatin1String("year")) {
        since = QDate(today.year(), 1, 1);
    } else if (date == QLatin1String("custom")) {
        since = options.value(QStringLiteral("dateFrom")).toDate();
        until = options.value(QStringLiteral("dateTo")).toDate().addDays(1);
    }
    if (since.isValid()) {
        parts << "(> (get-sent-date) " + QByteArray::number(QDateTime(since, QTime(0, 0)).toSecsSinceEpoch() - 1) + ")";
    }
    if (until.isValid()) {
        parts << "(< (get-sent-date) " + QByteArray::number(QDateTime(until, QTime(0, 0)).toSecsSinceEpoch()) + ")";
    }
    if (options.value(QStringLiteral("attachments")).toBool()) {
        parts << "(system-flag \"Attachments\")";
    }
    if (options.value(QStringLiteral("unread")).toBool()) {
        parts << "(not (system-flag \"Seen\"))";
    }
    if (options.value(QStringLiteral("flagged")).toBool()) {
        parts << "(system-flag \"Flagged\")";
    }
    return parts.join(' ');
}

QByteArray MailEngine::unreadExpression(const QString &words, const QVariantMap &options) const
{
    return "(match-all (and (not (system-flag \"Seen\")) " + searchRefiners(options) + (words.isEmpty() ? QByteArray() : ' ' + headerMatch(words)) + "))";
}

// Search runs in passes: the subjects and names kept on this PC first, at
// once; then the text of every message kept on this PC, newest first, the
// rows arriving as they are found; and, when asked, the server for mail
// not kept here. Each pass adds to the results without disturbing what is
// already shown, and a new search stops the old one's passes.
void MailEngine::search(const QString &text)
{
    const QString query = text.trimmed();
    if (query.isEmpty()) {
        clearSearch();
        return;
    }
    startSearch(query);
}

// Without words only for a saved search, which finds by the rest.
void MailEngine::startSearch(const QString &query)
{
    const bool started = !m_searchShown;
    m_searchShown = true;
    m_searchText = query;
    if (started) {
        m_messageModel->setFilter(QStringLiteral("all"));
        m_selected.clear();
        Q_EMIT selectedChanged();
    }
    Q_EMIT searchChanged();
    Q_EMIT folderChanged();

    if (m_searchCancel) {
        *m_searchCancel = true;
    }
    m_searchCancel = std::make_shared<std::atomic_bool>(false);
    ++m_generation;
    // The last results stay on show until the first pass of this one is
    // ready, so typing never flashes the list empty.
    m_searchFresh = true;
    m_searchKept = false;
    m_serverKeys.clear();
    const bool server = !query.isEmpty() && m_searchOptions.value(QStringLiteral("server")).toBool();
    m_searchPasses = server ? 2 : 1;
    Q_EMIT searchBusyChanged();
    runSearch(false);
    if (server) {
        searchServer(m_generation);
    }
}

void MailEngine::runSearch(bool again)
{
    const QString query = m_searchText;
    const int generation = m_generation;
    const std::shared_ptr<std::atomic_bool> cancel = m_searchCancel;
    const std::shared_ptr<QList<MessageRow>> gathered = again ? std::make_shared<QList<MessageRow>>() : nullptr;
    m_searchingAgain = again;
    const QList<QPair<QString, QString>> folders = searchFolderList(m_searchOptions);
    const QByteArray refiners = searchRefiners(m_searchOptions);
    const QByteArray textMatch = query.isEmpty() ? QByteArray() : headerMatch(query);
    const QByteArray headerExpr = query.isEmpty() && refiners.isEmpty() ? QByteArray("(match-all #t)")
                                                                        : "(match-all (and " + textMatch + " " + refiners + "))";
    const QByteArray restExpr = query.isEmpty() ? QByteArray() : "(match-all (and (not " + textMatch + ") " + refiners + "))";

    QPointer<MailEngine> self(this);
    runLocal([this, self, folders, query, headerExpr, restExpr, cancel, generation, gathered]() {
        QList<MessageRow> found;
        QList<Candidate> rest;
        QHash<QString, CamelFolder *> opened;
        for (const auto &[accountId, full] : folders) {
            if (*cancel) {
                return;
            }
            CamelFolder *folder = folderSync(accountId, full, nullptr);
            if (!folder) {
                continue;
            }
            opened.insert(accountId + keySep + full, folder);
            camel_folder_summary_prepare_fetch_all(camel_folder_get_folder_summary(folder), nullptr);
            if (GPtrArray *uids = camel_folder_search_by_expression(folder, headerExpr.constData(), nullptr, nullptr)) {
                for (guint i = 0; i < uids->len; ++i) {
                    if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                        if (!(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED)) {
                            found.append(rowFrom(accountId, full, mi));
                        }
                        g_object_unref(mi);
                    }
                }
                camel_folder_search_free(folder, uids);
            }
            if (GPtrArray *uids = restExpr.isEmpty() ? nullptr : camel_folder_search_by_expression(folder, restExpr.constData(), nullptr, nullptr)) {
                for (guint i = 0; i < uids->len; ++i) {
                    if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                        if (!(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED)) {
                            rest.append({accountId, full, str(camel_message_info_get_uid(mi)), qint64(camel_message_info_get_date_sent(mi))});
                        }
                        g_object_unref(mi);
                    }
                }
                camel_folder_search_free(folder, uids);
            }
        }
        if (gathered) {
            gathered->append(found);
        } else {
            QMetaObject::invokeMethod(self, [self, generation, found]() {
                if (self) {
                    self->addSearchRows(generation, found);
                }
            }, Qt::QueuedConnection);
        }
        if (query.isEmpty()) {
            return;
        }

        // Message text, from the copies kept on this PC only, so a message
        // never kept here is never fetched just to be searched. The index
        // answers for what it holds at once; a kept message it doesn't hold
        // yet is read here, once, and indexed on the way.
        SearchIndex &index = SearchIndex::instance();
        const QByteArray fts = SearchIndex::ftsQuery(query);
        const QStringList words = query.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        QHash<QString, QHash<QString, Candidate>> byFolder;
        for (const Candidate &c : std::as_const(rest)) {
            byFolder[c.accountId + keySep + c.folder].insert(c.uid, c);
        }
        struct Found {
            Candidate c;
            quint64 messageId = 0;
            qint64 textId = 0;
        };
        QList<Found> hits;
        QList<Candidate> notIndexed;
        for (auto it = byFolder.cbegin(); it != byFolder.cend(); ++it) {
            if (*cancel) {
                return;
            }
            const Candidate any = it.value().cbegin().value();
            for (const SearchIndex::Hit &h : index.match(any.accountId, any.folder, fts)) {
                if (const auto c = it.value().constFind(h.uid); c != it.value().cend()) {
                    hits.append({c.value(), h.messageId, h.textId});
                }
            }
            const QSet<QString> held = index.indexed(any.accountId, any.folder);
            for (const Candidate &c : it.value()) {
                if (!held.contains(c.uid)) {
                    notIndexed.append(c);
                }
            }
        }
        const auto newest = [](const Candidate &a, const Candidate &b) {
            return a.date > b.date;
        };
        std::sort(hits.begin(), hits.end(), [&newest](const Found &a, const Found &b) {
            return newest(a.c, b.c);
        });
        std::sort(notIndexed.begin(), notIndexed.end(), newest);

        const auto snippet = [&query, &words](const QString &body) {
            qsizetype at = body.indexOf(query, 0, Qt::CaseInsensitive);
            qsizetype length = query.size();
            for (qsizetype i = 0; at < 0 && i < words.size(); ++i) {
                at = body.indexOf(words.at(i), 0, Qt::CaseInsensitive);
                length = words.at(i).size();
            }
            return at < 0 ? QString() : snippetAround(body, at, length);
        };
        QList<MessageRow> batch;
        QElapsedTimer sinceSent;
        sinceSent.start();
        bool sentAny = false;
        const auto send = [&](bool always) {
            if (batch.isEmpty() || (!always && sinceSent.elapsed() <= 250)) {
                return;
            }
            if (gathered) {
                gathered->append(batch);
                batch.clear();
                return;
            }
            sentAny = true;
            QMetaObject::invokeMethod(self, [self, generation, batch]() {
                if (self) {
                    self->addSearchRows(generation, batch);
                }
            }, Qt::QueuedConnection);
            batch.clear();
            sinceSent.restart();
        };
        const auto add = [&](const Candidate &c, const QString &body, quint64 storedId) {
            CamelFolder *folder = opened.value(c.accountId + keySep + c.folder);
            CamelMessageInfo *mi = folder ? camel_folder_get_message_info(folder, c.uid.toUtf8().constData()) : nullptr;
            if (!mi) {
                return;
            }
            MessageRow row = rowFrom(c.accountId, c.folder, mi);
            g_object_unref(mi);
            if (storedId != 0 && row.messageId != 0 && storedId != row.messageId) {
                return;
            }
            const QString line = snippet(body);
            if (!line.isEmpty()) {
                row.preview = line;
            }
            batch.append(row);
        };
        // The first rows go at once, so results show while the rest are
        // still being put together.
        for (const Found &h : std::as_const(hits)) {
            if (*cancel) {
                return;
            }
            add(h.c, index.text(h.textId), h.messageId);
            send(!sentAny && batch.size() >= 30);
        }
        send(true);
        for (const Candidate &c : std::as_const(notIndexed)) {
            if (*cancel) {
                return;
            }
            CamelFolder *folder = opened.value(c.accountId + keySep + c.folder);
            if (!folder || !SearchIndex::isCached(folder, c.uid)) {
                continue;
            }
            const QString body = index.indexNow(folder, c.accountId, c.folder, c.uid);
            if (body.isEmpty() || !std::all_of(words.cbegin(), words.cend(), [&body](const QString &w) {
                    return body.contains(w, Qt::CaseInsensitive);
                })) {
                continue;
            }
            add(c, body, 0);
            send(false);
        }
        send(true);
    }, [this, generation, cancel, gathered]() {
        if (!gathered) {
            searchPassDone(generation);
            return;
        }
        m_searchingAgain = false;
        if (!*cancel) {
            searchedAgain(generation, *gathered);
        }
    });
}

// The server: only accounts connected now, and the text match goes to the
// server through Camel's IMAP search.
void MailEngine::searchServer(int generation)
{
    const QList<QPair<QString, QString>> folders = searchFolderList(m_searchOptions);
    const QByteArray refiners = searchRefiners(m_searchOptions);
    const std::shared_ptr<std::atomic_bool> cancel = m_searchCancel;
    QList<QPair<QString, QString>> online;
    for (const auto &pair : folders) {
        if (m_online && m_live.value(pair.first).connected) {
            online.append(pair);
        }
    }
    const QByteArray serverExpr = "(match-all (and (body-contains " + searchQuoted(m_searchText) + ") " + refiners + "))";
    auto serverRows = std::make_shared<QList<MessageRow>>();
    run([this, online, serverExpr, serverRows, cancel]() {
        for (const auto &[accountId, full] : online) {
            if (*cancel) {
                return;
            }
            CamelFolder *folder = folderSync(accountId, full, nullptr);
            if (!folder) {
                continue;
            }
            GPtrArray *uids = camel_folder_search_by_expression(folder, serverExpr.constData(), nullptr, nullptr);
            if (!uids) {
                continue;
            }
            for (guint i = 0; i < uids->len; ++i) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                    if (!(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED)) {
                        serverRows->append(rowFrom(accountId, full, mi));
                    }
                    g_object_unref(mi);
                }
            }
            camel_folder_search_free(folder, uids);
        }
    }, [this, generation, serverRows]() {
        if (generation == m_generation) {
            for (const MessageRow &r : std::as_const(*serverRows)) {
                m_serverKeys.insert(r.key());
            }
        }
        addSearchRows(generation, *serverRows);
        searchPassDone(generation);
    });
}

void MailEngine::searchEntered()
{
    if (m_searchText.isEmpty() || m_searchOptions.value(QStringLiteral("server")).toBool()) {
        return;
    }
    m_serverWanted = m_generation;
    if (m_searchPasses == 0) {
        searchPassDone(m_generation);
    }
}

void MailEngine::addSearchRows(int generation, const QList<MessageRow> &rows)
{
    if (generation != m_generation || !searching()) {
        return;
    }
    bool added = m_searchFresh;
    if (m_searchFresh) {
        m_searchFresh = false;
        m_searchRows.clear();
        m_searchKeys.clear();
        m_searchIds.clear();
    }
    QSet<QString> replaced;
    for (const MessageRow &r : rows) {
        const QString key = r.key();
        if (m_searchKeys.contains(key)) {
            continue;
        }
        // Gmail files one message under every label it has, and All Mail
        // (shown as Archive) holds them all: it is listed once, from the
        // label or Inbox rather than from All Mail.
        if (r.messageId != 0) {
            const QString id = r.accountId + keySep + QString::number(r.messageId);
            const QString seen = m_searchIds.value(id);
            if (!seen.isEmpty() && m_searchKeys.contains(seen)) {
                QString seenAccount, seenFolder, seenUid;
                splitKey(seen, &seenAccount, &seenFolder, &seenUid);
                const bool betterHere = roleOfFolder(seenAccount, seenFolder) == QLatin1String("archive")
                    && roleOfFolder(r.accountId, r.folder) != QLatin1String("archive");
                if (!betterHere) {
                    continue;
                }
                m_searchKeys.remove(seen);
                replaced.insert(seen);
            }
            m_searchIds.insert(id, key);
        }
        m_searchKeys.insert(key);
        m_searchRows.append(r);
        added = true;
    }
    if (!replaced.isEmpty()) {
        m_searchRows.erase(std::remove_if(m_searchRows.begin(), m_searchRows.end(), [&replaced](const MessageRow &r) {
            return replaced.contains(r.key());
        }), m_searchRows.end());
    }
    if (added) {
        m_messageModel->reset(m_searchRows);
    }
}

void MailEngine::searchPassDone(int generation)
{
    if (generation != m_generation) {
        return;
    }
    if (m_searchPasses > 0) {
        --m_searchPasses;
        Q_EMIT searchBusyChanged();
    }
    // Enter with next to nothing found on this PC asks the server too, as
    // Outlook offers to search further.
    if (m_searchPasses == 0 && m_serverWanted == generation) {
        m_serverWanted = 0;
        if (m_searchRows.size() < 5 && searching()) {
            ++m_searchPasses;
            Q_EMIT searchBusyChanged();
            searchServer(generation);
        }
    }
}

void MailEngine::setSearchOption(const QString &name, const QVariant &value)
{
    setSearchOptions({{name, value}});
}

void MailEngine::setSearchOptions(const QVariantMap &values)
{
    bool changed = false;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const QVariant &value = it.value();
        const bool unset = !value.isValid() || value.isNull() || (value.typeId() == QMetaType::QString && value.toString().isEmpty())
            || (value.typeId() == QMetaType::Bool && !value.toBool());
        if (unset ? !m_searchOptions.contains(it.key()) : m_searchOptions.value(it.key()) == value) {
            continue;
        }
        changed = true;
        if (unset) {
            m_searchOptions.remove(it.key());
        } else {
            m_searchOptions.insert(it.key(), value);
        }
    }
    if (!changed) {
        return;
    }
    if (searching()) {
        startSearch(m_searchText);
    } else {
        Q_EMIT searchChanged();
    }
}

QVariantList MailEngine::searchSenders() const
{
    QHash<QString, int> counts;
    QHash<QString, QString> names;
    for (const MessageRow &r : m_searchRows) {
        const QString address = r.fromAddress.toLower();
        if (address.isEmpty()) {
            continue;
        }
        counts[address] += 1;
        if (!names.contains(address)) {
            names.insert(address, r.fromName.isEmpty() ? r.fromAddress : r.fromName);
        }
    }
    QStringList addresses = counts.keys();
    std::sort(addresses.begin(), addresses.end(), [&counts](const QString &a, const QString &b) {
        return counts.value(a) > counts.value(b) || (counts.value(a) == counts.value(b) && a < b);
    });
    QVariantList out;
    for (const QString &address : addresses.mid(0, 8)) {
        out.append(QVariantMap{{QStringLiteral("name"), names.value(address)}, {QStringLiteral("address"), address}});
    }
    return out;
}

QVariantList MailEngine::topMessages(const QString &text, int limit) const
{
    QVariantList out;
    for (const SearchIndex::Top &t : SearchIndex::instance().top(text, limit)) {
        // Where the list would show it: a real folder rather than Gmail's
        // All Mail, and never Deleted items or Junk email.
        int pick = -1;
        bool archived = false;
        for (int i = 0; i < t.folders.size() && (pick < 0 || archived); ++i) {
            const auto &folders = m_live.value(t.accountId).folders;
            const auto f = std::find_if(folders.cbegin(), folders.cend(), [&](const FolderEntry &e) {
                return e.fullName == t.folders.at(i);
            });
            if (f == folders.cend() || f->role == QLatin1String("trash") || f->role == QLatin1String("junk")) {
                continue;
            }
            if (pick < 0 || f->role != QLatin1String("archive")) {
                pick = i;
                archived = f->role == QLatin1String("archive");
            }
        }
        if (pick < 0) {
            continue;
        }
        const QString key = t.accountId + keySep + t.folders.at(pick) + keySep + t.uids.at(pick);
        if (m_pendingGone.contains(key)) {
            continue;
        }
        QString name;
        QString address;
        parseAddress(t.sender.toUtf8().constData(), &name, &address);
        out.append(QVariantMap{{QStringLiteral("key"), key},
                               {QStringLiteral("subject"), t.subject.isEmpty() ? tr("(No subject)") : t.subject},
                               {QStringLiteral("from"), name},
                               {QStringLiteral("date"), QDateTime::fromSecsSinceEpoch(t.date)}});
        if (out.size() >= limit) {
            break;
        }
    }
    return out;
}

QVariantList MailEngine::searchFolderChoices() const
{
    QVariantList out;
    const bool several = m_store.accounts().size() > 1;
    for (const Account &a : m_store.accounts()) {
        for (const FolderEntry &f : m_live.value(a.id).folders) {
            const QString label = folderLabel(a.id, f.fullName);
            out.append(QVariantMap{{QStringLiteral("key"), a.id + keySep + f.fullName},
                                   {QStringLiteral("name"), several ? QStringLiteral("%1, %2").arg(label, a.name) : label}});
        }
    }
    return out;
}

bool MailEngine::inBinOrJunk(const QString &key) const
{
    QString accountId;
    QString folder;
    QString uid;
    if (!splitKey(key, &accountId, &folder, &uid)) {
        return false;
    }
    for (const FolderEntry &f : m_live.value(accountId).folders) {
        if (f.fullName == folder) {
            return f.role == QLatin1String("trash") || f.role == QLatin1String("junk");
        }
    }
    return false;
}

bool MailEngine::isDraft(const QString &key) const
{
    QString accountId;
    QString folder;
    QString uid;
    if (!splitKey(key, &accountId, &folder, &uid)) {
        return false;
    }
    for (const FolderEntry &f : m_live.value(accountId).folders) {
        if (f.fullName == folder) {
            return f.role == QLatin1String("drafts");
        }
    }
    return false;
}

namespace
{
QByteArray sexpString(const QString &text)
{
    QByteArray escaped = text.toUtf8();
    escaped.replace("\\", "\\\\").replace("\"", "\\\"");
    return "\"" + escaped + "\"";
}
}

void MailEngine::findWith(const QString &address, int limit)
{
    const QString who = address.trimmed().toLower();
    if (who.isEmpty()) {
        Q_EMIT foundWith(address, {});
        return;
    }
    QList<QPair<QString, QString>> folders;
    for (const Account &a : m_store.accounts()) {
        for (const FolderEntry &f : m_live.value(a.id).folders) {
            if (f.role != QLatin1String("trash") && f.role != QLatin1String("junk") && f.role != QLatin1String("drafts")) {
                folders.append({a.id, f.fullName});
            }
        }
    }
    auto rows = std::make_shared<QList<MessageRow>>();
    run([this, folders, who, rows]() {
        const QByteArray q = sexpString(who);
        const QByteArray expr = "(match-all (or (header-contains \"from\" " + q + ") (header-contains \"to\" " + q
            + ") (header-contains \"cc\" " + q + ")))";
        for (const auto &[accountId, full] : folders) {
            CamelFolder *folder = folderSync(accountId, full, nullptr);
            if (!folder) {
                continue;
            }
            GPtrArray *uids = camel_folder_search_by_expression(folder, expr.constData(), nullptr, nullptr);
            if (!uids) {
                continue;
            }
            for (guint i = 0; i < uids->len; ++i) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                    if (!(camel_message_info_get_flags(mi) & CAMEL_MESSAGE_DELETED)) {
                        rows->append(rowFrom(accountId, full, mi));
                    }
                    g_object_unref(mi);
                }
            }
            camel_folder_search_free(folder, uids);
        }
    }, [this, address, limit, rows]() {
        std::sort(rows->begin(), rows->end(), [](const MessageRow &a, const MessageRow &b) {
            return a.date > b.date;
        });
        QVariantList out;
        for (const MessageRow &r : std::as_const(*rows)) {
            if (limit > 0 && out.size() >= limit) {
                break;
            }
            out << QVariantMap{
                {QStringLiteral("key"), r.key()},
                {QStringLiteral("subject"), r.subject.isEmpty() ? tr("(No subject)") : r.subject},
                {QStringLiteral("preview"), r.preview},
                {QStringLiteral("time"), MessageModel::timeLabel(r.date)},
                {QStringLiteral("unread"), r.unread},
            };
        }
        Q_EMIT foundWith(address, out);
    });
}

void MailEngine::findFlagged()
{
    QList<QPair<QString, QString>> folders;
    for (const Account &a : m_store.accounts()) {
        for (const FolderEntry &f : m_live.value(a.id).folders) {
            if (f.role != QLatin1String("trash") && f.role != QLatin1String("junk")) {
                folders.append({a.id, f.fullName});
            }
        }
    }
    auto rows = std::make_shared<QList<MessageRow>>();
    run([this, folders, rows]() {
        for (const auto &[accountId, full] : folders) {
            CamelFolder *folder = folderSync(accountId, full, nullptr);
            if (!folder) {
                continue;
            }
            GPtrArray *uids = camel_folder_search_by_expression(folder, "(match-all (system-flag \"Flagged\"))", nullptr, nullptr);
            if (!uids) {
                continue;
            }
            for (guint i = 0; i < uids->len; ++i) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                    const guint32 flags = camel_message_info_get_flags(mi);
                    if ((flags & CAMEL_MESSAGE_FLAGGED) && !(flags & CAMEL_MESSAGE_DELETED)) {
                        rows->append(rowFrom(accountId, full, mi));
                    }
                    g_object_unref(mi);
                }
            }
            camel_folder_search_free(folder, uids);
        }
    }, [this, rows]() {
        std::sort(rows->begin(), rows->end(), [](const MessageRow &a, const MessageRow &b) {
            return a.date > b.date;
        });
        QVariantList out;
        for (const MessageRow &r : std::as_const(*rows)) {
            out << QVariantMap{
                {QStringLiteral("key"), r.key()},
                {QStringLiteral("subject"), r.subject.isEmpty() ? tr("(No subject)") : r.subject},
                {QStringLiteral("from"), r.fromName.isEmpty() ? r.fromAddress : r.fromName},
                {QStringLiteral("date"), r.date},
                {QStringLiteral("due"), r.due.isValid() ? QVariant(r.due) : QVariant()},
            };
        }
        Q_EMIT flaggedFound(out);
    });
}

void MailEngine::clearSearch()
{
    if (!searching()) {
        return;
    }
    m_searchText.clear();
    m_searchShown = false;
    if (m_searchCancel) {
        *m_searchCancel = true;
    }
    // Where to look stays as chosen, as Outlook keeps it; the narrowing
    // starts afresh with the next search.
    for (const char *refiner : {"from", "date", "dateFrom", "dateTo", "folder", "attachments", "unread", "flagged"}) {
        m_searchOptions.remove(QLatin1String(refiner));
    }
    leaveSavedSearch();
    m_searchRows.clear();
    m_searchKeys.clear();
    if (m_searchPasses > 0) {
        m_searchPasses = 0;
        Q_EMIT searchBusyChanged();
    }
    Q_EMIT searchChanged();
    Q_EMIT folderChanged();
    reloadMessages();
}

QVariantMap MailEngine::account(const QString &id) const
{
    const Account *a = m_store.find(id);
    return a ? a->toMap() : QVariantMap();
}

int MailEngine::testAccount(const QVariantMap &settings, const QString &password)
{
    const Account account = Account::fromMap(settings);
    const int test = m_nextTest++;
    m_tests.insert(test, g_cancellable_new());
    if (!password.isEmpty() || !m_store.find(account.id)) {
        runTest(test, account, password);
        return test;
    }
    // Asked for afresh rather than taken from the session, where it can
    // still be missing.
    m_store.readPassword(account.id, [this, test, account](const QString &saved) {
        if (!saved.isEmpty()) {
            runTest(test, account, saved);
        } else if (GCancellable *cancellable = m_tests.take(test)) {
            g_object_unref(cancellable);
            QMetaObject::invokeMethod(this, [this, test]() {
                Q_EMIT accountTested(false, tr("Wild OS Mail needs your password again."), {{QStringLiteral("test"), test}});
            }, Qt::QueuedConnection);
        }
    });
    return test;
}

void MailEngine::cancelTest(int test)
{
    if (GCancellable *cancellable = m_tests.take(test)) {
        g_cancellable_cancel(cancellable);
        g_object_unref(cancellable);
    }
}

void MailEngine::runTest(int test, const Account &account, const QString &password)
{
    GCancellable *cancellable = m_tests.value(test);
    if (!cancellable) {
        return;
    }
    const QString testId = QStringLiteral("test-") + AccountStore::newId();
    Session::instance().setPassword(testId, password);
    Session::instance().setOAuth(testId, account.auth);
    CamelSession *session = Session::instance().camel();
    GError *error = nullptr;
    CamelService *store = camel_session_add_service(session, testId.toUtf8().constData(), "imapx", CAMEL_PROVIDER_STORE, &error);
    if (error) {
        qCWarning(mailLog) << "couldn't create the incoming mail service:" << error->message;
    }
    g_clear_error(&error);
    CamelService *smtp = camel_session_add_service(session, (testId + QStringLiteral(".smtp")).toUtf8().constData(), "smtp", CAMEL_PROVIDER_TRANSPORT, &error);
    if (error) {
        qCWarning(mailLog) << "couldn't create the outgoing mail service:" << error->message;
    }
    g_clear_error(&error);
    if (!store || !smtp) {
        g_clear_object(&store);
        g_clear_object(&smtp);
        g_object_unref(m_tests.take(test));
        QMetaObject::invokeMethod(this, [this, test]() {
            Q_EMIT accountTested(false, tr("Mail couldn't start a connection. Close Mail and open it again."), {{QStringLiteral("test"), test}});
        }, Qt::QueuedConnection);
        return;
    }
    configure(store, smtp, account);
    auto message = std::make_shared<QString>();
    auto details = std::make_shared<QVariantMap>(QVariantMap{{QStringLiteral("test"), test}});
    auto ok = std::make_shared<bool>(false);
    // A server that never answers gets 45 seconds, then the person is told,
    // rather than left watching a spinner.
    g_object_ref(cancellable);
    QTimer::singleShot(45000, this, [cancellable]() {
        g_cancellable_cancel(cancellable);
        g_object_unref(cancellable);
    });
    g_object_ref(cancellable);
    qCInfo(mailLog) << "testing account" << account.imapHost << account.imapPort << account.imapSecurity << account.smtpHost << account.smtpPort
                    << account.smtpSecurity << "sign-in" << account.auth;
    run([store, smtp, account, message, details, ok, cancellable]() {
        using ConnectionCheck::Problem;
        // Tried on its own first: Camel can't say what is wrong with a
        // server, and waits forever on one that isn't IMAP.
        const auto unusable = [&](const ConnectionCheck::Server &server) {
            const Problem problem = ConnectionCheck::probe(server, cancellable);
            if (problem == Problem::Pop3 && !server.outgoing) {
                const ConnectionCheck::Server imap = ConnectionCheck::imapInstead(server, cancellable);
                if (!imap.host.isEmpty()) {
                    details->insert(QStringLiteral("imapHost"), imap.host);
                    details->insert(QStringLiteral("imapPort"), imap.port);
                    details->insert(QStringLiteral("imapSecurity"), imap.security);
                }
            }
            *message = ConnectionCheck::describe(problem, server);
            return !message->isEmpty();
        };
        const auto failed = [&](const ConnectionCheck::Server &server, GError *gerror) {
            if (g_cancellable_is_cancelled(cancellable)) {
                *message = ConnectionCheck::describe(Problem::NoAnswer, server);
            } else if (g_error_matches(gerror, CAMEL_SERVICE_ERROR, CAMEL_SERVICE_ERROR_CANT_AUTHENTICATE)) {
                qCWarning(mailLog) << "not signed in:" << gerror->message;
                *message = MailEngine::tr("%1 didn't accept the username or the password.").arg(server.host);
            } else {
                const QString reason = plainError(gerror, MailEngine::tr("Check the server name, the port and the security setting."));
                *message = (server.outgoing ? MailEngine::tr("The outgoing mail server couldn't be reached. %1") : MailEngine::tr("The incoming mail server couldn't be reached. %1")).arg(reason);
            }
            g_clear_error(&gerror);
        };
        GError *gerror = nullptr;
        if (unusable(incomingOf(account))) {
            return;
        }
        camel_offline_store_set_online_sync(CAMEL_OFFLINE_STORE(store), TRUE, cancellable, nullptr);
        qCInfo(mailLog) << "connecting to incoming server";
        if (!camel_service_connect_sync(store, cancellable, &gerror)) {
            failed(incomingOf(account), gerror);
            return;
        }
        qCInfo(mailLog) << "incoming server signed in";
        camel_service_disconnect_sync(store, TRUE, nullptr, nullptr);
        if (unusable(outgoingOf(account))) {
            return;
        }
        // Picks a sign-in method the outgoing server offers.
        // Google and Microsoft accounts keep XOAUTH2.
        const char *mechanism = nullptr;
        if (!account.signsInWithOAuth() && account.smtpSignIn) {
            GList *types = camel_service_query_auth_types_sync(smtp, cancellable, nullptr);
            for (GList *l = types; l; l = l->next) {
                auto *type = static_cast<CamelServiceAuthType *>(l->data);
                if (g_strcmp0(type->authproto, "PLAIN") == 0) {
                    mechanism = "PLAIN";
                    break;
                }
                if (g_strcmp0(type->authproto, "LOGIN") == 0) {
                    mechanism = "LOGIN";
                }
            }
            g_list_free(types);
        }
        if (mechanism) {
            details->insert(QStringLiteral("smtpMechanism"), QString::fromLatin1(mechanism));
            CamelSettings *s = camel_service_ref_settings(smtp);
            g_object_set(s, "auth-mechanism", mechanism, nullptr);
            g_object_unref(s);
        }
        qCInfo(mailLog) << "connecting to outgoing server with" << (mechanism ? mechanism : "default");
        if (!camel_service_connect_sync(smtp, cancellable, &gerror)) {
            failed(outgoingOf(account), gerror);
            return;
        }
        camel_service_disconnect_sync(smtp, TRUE, nullptr, nullptr);
        qCInfo(mailLog) << "outgoing server signed in";
        *ok = true;
    }, [this, session, store, smtp, test, testId, message, details, ok, cancellable]() {
        g_object_unref(cancellable);
        camel_session_remove_service(session, store);
        camel_session_remove_service(session, smtp);
        Session::instance().setPassword(testId, {});
        if (GCancellable *mine = m_tests.take(test)) {
            g_object_unref(mine);
            Q_EMIT accountTested(*ok, *message, *details);
        }
    });
}

void MailEngine::saveAccount(const QVariantMap &settings, const QString &password)
{
    Account account = Account::fromMap(settings);
    if (account.id.isEmpty()) {
        account.id = AccountStore::newId();
    }
    if (account.name == account.email && m_store.accounts().isEmpty()) {
        account.name = tr("Personal");
    }
    Session::instance().setPassword(account.id, password);
    Session::instance().setOAuth(account.id, account.auth);
    m_store.writePassword(account.id, password);
    m_store.add(account);
    startAccount(account);
    Session::instance().setPassword(account.id, password);
    connectAccount(account.id);
    rebuildFolderModel();
    if (m_store.accounts().size() == 1) {
        openFolder({}, QStringLiteral("inbox"));
    }
    Q_EMIT accountSaved(account.id);
}

void MailEngine::updateAccount(const QVariantMap &settings)
{
    Account account = Account::fromMap(settings);
    if (!m_store.find(account.id)) {
        return;
    }
    m_store.update(account);
    if (m_live.contains(account.id)) {
        configure(CAMEL_SERVICE(m_live[account.id].store), m_live[account.id].smtp, account);
    }
    rebuildFolderModel();
}

void MailEngine::changeServers(const QVariantMap &settings, const QString &password)
{
    const Account given = Account::fromMap(settings);
    const Account *kept = m_store.find(given.id);
    if (!kept || kept->signsInWithOAuth() || !m_live.contains(given.id)) {
        return;
    }
    Account account = *kept;
    account.imapHost = given.imapHost;
    account.imapPort = given.imapPort;
    account.imapSecurity = given.imapSecurity;
    account.user = given.user;
    account.smtpHost = given.smtpHost;
    account.smtpPort = given.smtpPort;
    account.smtpSecurity = given.smtpSecurity;
    account.smtpUser = given.smtpUser;
    account.smtpSignIn = given.smtpSignIn;
    account.smtpMechanism = given.smtpMechanism;
    const QString id = account.id;
    if (!password.isEmpty()) {
        Session::instance().setPassword(id, password);
        m_store.writePassword(id, password, [this](bool ok) {
            if (!ok) {
                Q_EMIT notice(tr("The new password works for now but couldn't be saved, so Mail will ask for it again."));
            }
        });
    }
    CamelService *store = nullptr;
    CamelService *smtp = nullptr;
    int servers = 0;
    {
        QMutexLocker lock(&m_folderLock);
        Live &live = m_live[id];
        servers = ++live.servers;
        live.connected = false;
        if (live.connecting) {
            g_cancellable_cancel(live.connecting.get());
            live.connecting.reset();
        }
        store = CAMEL_SERVICE(live.store);
        smtp = live.smtp;
        // Before disconnecting: anything that connects from here on goes to
        // the new server.
        configure(store, smtp, account);
    }
    m_refreshFailures.remove(id);
    m_store.update(account);
    setProblem(id, {}, {});
    if (store) {
        g_object_ref(store);
    }
    if (smtp) {
        g_object_ref(smtp);
    }
    // The connections to the old servers go first, also one still being
    // tried, which would otherwise answer for the new one. The mail on this
    // PC is kept under the account's id, whatever its server is called.
    run([store, smtp]() {
        for (CamelService *service : {store, smtp}) {
            if (service) {
                camel_service_disconnect_sync(service, FALSE, nullptr, nullptr);
            }
        }
    }, [this, id, servers, store, smtp]() {
        if (m_live.contains(id) && m_live[id].servers == servers) {
            for (const QFileInfo &file : QDir(outboxDir(id)).entryInfoList({QStringLiteral("*.eml")}, QDir::Files)) {
                // Mail the old server turned down gets its tries again.
                m_outboxFailures.remove(file.filePath());
            }
            if (!Session::instance().password(id).isEmpty()) {
                connectAccount(id);
            }
        }
        if (store) {
            g_object_unref(store);
        }
        if (smtp) {
            g_object_unref(smtp);
        }
    });
}

void MailEngine::removeAccount(const QString &id)
{
    stopAccount(id);
    m_store.remove(id);
    SearchIndex::instance().forgetAccount(id);
    if (m_muted.removeAccount(id)) {
        mutedMoved();
    }
    m_saved.removeAccount(id);
    Q_EMIT savedSearchesChanged();
    // What was kept on this PC for the account goes with it.
    QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/") + id).removeRecursively();
    QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/") + id).removeRecursively();
    QDir(outboxDir(id)).removeRecursively();
    if (m_folderAccount == id) {
        openFolder({}, QStringLiteral("inbox"));
    } else {
        reloadMessages();
    }
    rebuildFolderModel();
    Q_EMIT problemsChanged();
}

namespace
{
QString rulesPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/rules.json");
}
}

void MailEngine::loadRules()
{
    QFile file(rulesPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    m_rules = QJsonDocument::fromJson(file.readAll()).array().toVariantList();
    // The first rules (one condition, one action, no name or account) in
    // the shape of the rule editor's.
    bool changed = false;
    for (QVariant &v : m_rules) {
        QVariantMap rule = v.toMap();
        if (rule.contains(QStringLiteral("conditions"))) {
            continue;
        }
        const QString field = rule.value(QStringLiteral("field"), QStringLiteral("from")).toString();
        const QString text = rule.value(QStringLiteral("contains")).toString();
        QVariantMap action{{QStringLiteral("type"), rule.value(QStringLiteral("action")).toString()}};
        if (action.value(QStringLiteral("type")) == QLatin1String("move")) {
            action.insert(QStringLiteral("folder"), rule.value(QStringLiteral("folder")));
        }
        QString accountId = rule.value(QStringLiteral("accountId")).toString();
        if (accountId.isEmpty() && !m_store.accounts().isEmpty()) {
            accountId = m_store.accounts().first().id;
        }
        v = QVariantMap{{QStringLiteral("id"), AccountStore::newId()},
                        {QStringLiteral("name"), text},
                        {QStringLiteral("enabled"), rule.value(QStringLiteral("enabled"), true)},
                        {QStringLiteral("accountId"), accountId},
                        {QStringLiteral("match"), QStringLiteral("any")},
                        {QStringLiteral("conditions"), QVariantList{QVariantMap{{QStringLiteral("field"), field}, {QStringLiteral("text"), text}}}},
                        {QStringLiteral("actions"), QVariantList{action}},
                        {QStringLiteral("stop"), true}};
        changed = true;
    }
    if (changed) {
        setRules(m_rules);
    }
}

void MailEngine::setRules(const QVariantList &rules)
{
    m_rules = rules;
    QDir().mkpath(QFileInfo(rulesPath()).absolutePath());
    QSaveFile file(rulesPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonArray::fromVariantList(rules)).toJson());
        file.commit();
    }
    Q_EMIT rulesChanged();
}

namespace
{
// Whether one rule's conditions hold for a message: any of them, or all.
bool ruleMatches(const QVariantMap &rule, const MessageRow &r, const QSet<QString> &bodyHits = {})
{
    const QVariantList conditions = rule.value(QStringLiteral("conditions")).toList();
    if (conditions.isEmpty()) {
        return false;
    }
    const bool all = rule.value(QStringLiteral("match")).toString() == QLatin1String("all");
    for (const QVariant &c : conditions) {
        const QVariantMap condition = c.toMap();
        const QString field = condition.value(QStringLiteral("field")).toString();
        const QString text = condition.value(QStringLiteral("text")).toString().trimmed();
        bool holds = false;
        if (field == QLatin1String("list")) {
            holds = r.list;
        } else if (field == QLatin1String("attachment")) {
            holds = r.attachment;
        } else if (field == QLatin1String("body")) {
            holds = !text.isEmpty() && bodyHits.contains(r.uid + keySep + text);
        } else if (field == QLatin1String("larger") || field == QLatin1String("smaller")) {
            // Sizes are given in KB, as Outlook asks for them.
            const qint64 limit = condition.value(QStringLiteral("size")).toLongLong() * 1024;
            holds = limit > 0 && (field == QLatin1String("larger") ? r.size > limit : r.size < limit);
        } else if (field == QLatin1String("before") || field == QLatin1String("after")) {
            const QDate day = QDate::fromString(condition.value(QStringLiteral("date")).toString(), Qt::ISODate);
            holds = day.isValid() && (field == QLatin1String("before") ? r.date.date() < day : r.date.date() > day);
        } else if (!text.isEmpty()) {
            const QString haystack = field == QLatin1String("subject") ? r.subject
                : field == QLatin1String("to")                         ? r.to + QLatin1Char(' ') + r.toAddress
                                                                       : r.fromName + QLatin1Char(' ') + r.fromAddress;
            holds = haystack.contains(text, Qt::CaseInsensitive);
        }
        if (all && !holds) {
            return false;
        }
        if (!all && holds) {
            return true;
        }
    }
    return all;
}
}

QSet<QString> MailEngine::applyRules(const QList<MessageRow> &rows, const QString &onlyRule)
{
    QSet<QString> handled;
    if (m_rules.isEmpty() || rows.isEmpty()) {
        return handled;
    }
    // Keys per action, so each action runs once for all its messages. Marks
    // (read, flag, pin) go before the one move a message can make, which
    // the last rule to ask for one decides.
    QHash<QString, QStringList> marks;
    QHash<QString, QString> moveOf;
    for (const MessageRow &r : rows) {
        for (const QVariant &v : std::as_const(m_rules)) {
            const QVariantMap rule = v.toMap();
            if (!onlyRule.isEmpty() && rule.value(QStringLiteral("id")).toString() != onlyRule) {
                continue;
            }
            if (rule.contains(QStringLiteral("sweep"))) {
                continue;
            }
            if ((onlyRule.isEmpty() && !rule.value(QStringLiteral("enabled"), true).toBool())
                || rule.value(QStringLiteral("accountId")).toString() != r.accountId || !ruleMatches(rule, r, m_bodyHits)) {
                continue;
            }
            for (const QVariant &a : rule.value(QStringLiteral("actions")).toList()) {
                const QVariantMap action = a.toMap();
                const QString type = action.value(QStringLiteral("type")).toString();
                if (type == QLatin1String("move")) {
                    const QString folder = action.value(QStringLiteral("folder")).toString();
                    if (!folder.isEmpty() && folder != r.folder) {
                        moveOf.insert(r.key(), QStringLiteral("move\x1f") + folder);
                    }
                } else if (type == QLatin1String("archive") || type == QLatin1String("delete") || type == QLatin1String("junk")) {
                    moveOf.insert(r.key(), type);
                } else if (type == QLatin1String("pin")) {
                    if (!r.pinned) {
                        marks[type].append(r.key());
                    }
                } else if (!type.isEmpty()) {
                    marks[type].append(r.key());
                }
                if (type != QLatin1String("flag") && type != QLatin1String("pin")) {
                    handled.insert(r.key());
                }
            }
            if (rule.value(QStringLiteral("stop")).toBool()) {
                break;
            }
        }
    }
    QHash<QString, QStringList> moves;
    for (auto it = moveOf.cbegin(); it != moveOf.cend(); ++it) {
        moves[it.value()].append(it.key());
    }
    m_quiet = true;
    setReadKeys(marks.value(QStringLiteral("read")), true);
    setFlaggedKeys(marks.value(QStringLiteral("flag")), true);
    for (const QString &key : marks.value(QStringLiteral("pin"))) {
        togglePin(key);
    }
    for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
        if (it.key().startsWith(QLatin1String("move\x1f"))) {
            moveKeys(it.value(), it.key().mid(5));
        } else if (it.key() == QLatin1String("archive")) {
            archiveKeys(it.value());
        } else if (it.key() == QLatin1String("delete")) {
            removeKeys(it.value());
        } else if (it.key() == QLatin1String("junk")) {
            junkKeys(it.value());
        }
    }
    m_quiet = false;
    return handled;
}

int MailEngine::countRuleMatches(const QVariantMap &rule) const
{
    int count = 0;
    for (const MessageRow &r : m_lastInbox.value(rule.value(QStringLiteral("accountId")).toString())) {
        count += ruleMatches(rule, r) ? 1 : 0;
    }
    return count;
}

void MailEngine::runRule(const QString &id)
{
    QString accountId;
    for (const QVariant &v : std::as_const(m_rules)) {
        if (v.toMap().value(QStringLiteral("id")).toString() == id) {
            accountId = v.toMap().value(QStringLiteral("accountId")).toString();
        }
    }
    const int count = applyRules(m_lastInbox.value(accountId), id).size();
    Q_EMIT notice(count == 0 ? tr("No messages in the Inbox matched this rule.")
                  : count == 1 ? tr("The rule took care of 1 message.")
                               : tr("The rule took care of %1 messages.").arg(count));
}

namespace
{
// A Graph request for the signed-in person's mailbox settings, waited for
// here (it runs on a worker thread).
QJsonObject graphMailbox(const QString &token, const QByteArray &patch, QString *error)
{
    MailNetwork network;
    network.setCookieJar(nullptr);
    QNetworkRequest request{QUrl(QStringLiteral("https://graph.microsoft.com/v1.0/me/mailboxSettings"))};
    request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(30000);
    QNetworkReply *reply = patch.isEmpty() ? network.get(request) : network.sendCustomRequest(request, "PATCH", patch);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QJsonObject json = QJsonDocument::fromJson(reply->readAll()).object();
    if (reply->error() != QNetworkReply::NoError) {
        const QString message = json.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
        *error = message.isEmpty() ? reply->errorString() : message;
    }
    delete reply;
    return json;
}

QJsonObject graphTime(const QDateTime &when)
{
    return {{QStringLiteral("dateTime"), when.toUTC().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss"))}, {QStringLiteral("timeZone"), QStringLiteral("UTC")}};
}

QDateTime fromGraphTime(const QJsonObject &o)
{
    QDateTime t = QDateTime::fromString(o.value(QStringLiteral("dateTime")).toString().left(19), QStringLiteral("yyyy-MM-ddTHH:mm:ss"));
    if (o.value(QStringLiteral("timeZone")).toString() == QLatin1String("UTC")) {
        t.setTimeZone(QTimeZone::UTC);
    }
    return t.toLocalTime();
}

QString plainFromHtml(const QString &html)
{
    return QTextDocumentFragment::fromHtml(html).toPlainText().trimmed();
}

QString htmlFromPlain(const QString &text)
{
    return QStringLiteral("<html><body><p>") + text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</p></body></html>");
}
}

void MailEngine::loadAutoReply(const QString &accountId)
{
    const Account *account = m_store.find(accountId);
    if (!account) {
        return;
    }
    const bool personal = QRegularExpression(QStringLiteral("@(outlook|hotmail|live|msn)\\."), QRegularExpression::CaseInsensitiveOption).match(account->email).hasMatch();
    if (account->auth != QLatin1String("microsoft")) {
        Q_EMIT autoReplyLoaded(accountId, {{QStringLiteral("enabled"), account->autoReply},
                                           {QStringLiteral("message"), account->autoReplyMessage},
                                           {QStringLiteral("start"), account->autoReplyStart},
                                           {QStringLiteral("end"), account->autoReplyEnd},
                                           {QStringLiteral("subject"), account->autoReplySubject},
                                           {QStringLiteral("audience"), account->autoReplyAudience},
                                           {QStringLiteral("server"), false},
                                           {QStringLiteral("sieve"), QSettings().value(QStringLiteral("autoReplyOnServer/") + accountId, false).toBool()}});
        return;
    }
    const QString refresh = Session::instance().password(accountId);
    auto result = std::make_shared<QVariantMap>();
    run([refresh, result, personal]() {
        QVariantMap &r = *result;
        r.insert(QStringLiteral("server"), true);
        r.insert(QStringLiteral("personal"), personal);
        QString token, error;
        bool consent = false;
        if (!MicrosoftSignIn::settingsToken(refresh, &token, &error, &consent)) {
            r.insert(QStringLiteral("needsSignIn"), consent);
            r.insert(QStringLiteral("error"), consent ? MailEngine::tr("Sign in again to let Mail set automatic replies for this account.")
                                                      : MailEngine::tr("Microsoft didn't answer. %1").arg(error));
            return;
        }
        const QJsonObject settings = graphMailbox(token, {}, &error).value(QStringLiteral("automaticRepliesSetting")).toObject();
        if (!error.isEmpty()) {
            r.insert(QStringLiteral("error"), MailEngine::tr("Microsoft didn't answer. %1").arg(error));
            return;
        }
        const QString status = settings.value(QStringLiteral("status")).toString();
        r.insert(QStringLiteral("enabled"), status == QLatin1String("alwaysEnabled") || status == QLatin1String("scheduled"));
        r.insert(QStringLiteral("message"), plainFromHtml(settings.value(QStringLiteral("internalReplyMessage")).toString()));
        const QString external = settings.value(QStringLiteral("externalAudience")).toString();
        r.insert(QStringLiteral("audience"), external == QLatin1String("all") ? QStringLiteral("all")
                     : external == QLatin1String("contactsOnly") ? QStringLiteral("contacts") : QStringLiteral("organisation"));
        if (status == QLatin1String("scheduled")) {
            r.insert(QStringLiteral("start"), fromGraphTime(settings.value(QStringLiteral("scheduledStartDateTime")).toObject()));
            r.insert(QStringLiteral("end"), fromGraphTime(settings.value(QStringLiteral("scheduledEndDateTime")).toObject()));
        }
    }, [this, accountId, result]() {
        Q_EMIT autoReplyLoaded(accountId, *result);
    });
}

namespace
{
// ManageSieve (RFC 5804) on the IMAP server's host: where a provider runs
// it, automatic replies become a Sieve vacation script and go out from the
// server while this PC is off, as Microsoft's do. The script is Mail's own;
// a provider with someone else's script active is left alone.
const QString sieveScriptName = QStringLiteral("wildos-automatic-reply");

bool sieveRead(QSslSocket &socket, QString *last, QStringList *lines = nullptr)
{
    for (;;) {
        while (!socket.canReadLine()) {
            if (!socket.waitForReadyRead(15000)) {
                return false;
            }
        }
        const QString line = QString::fromUtf8(socket.readLine()).trimmed();
        if (line.startsWith(QLatin1String("OK")) || line.startsWith(QLatin1String("NO")) || line.startsWith(QLatin1String("BYE"))) {
            *last = line;
            return line.startsWith(QLatin1String("OK"));
        }
        if (lines) {
            lines->append(line);
        }
    }
}

bool sieveSend(QSslSocket &socket, const QByteArray &command, QString *last, QStringList *lines = nullptr)
{
    socket.write(command);
    socket.flush();
    return sieveRead(socket, last, lines);
}

QByteArray sieveQuoted(const QString &text)
{
    QString t = text;
    t.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return "\"" + t.toUtf8() + "\"";
}

// Returns false with *unsupported set when the server has no ManageSieve,
// or holds a script of someone else's that Mail mustn't replace.
bool sieveVacation(const QString &host, const QString &user, const QString &password, const QByteArray &script, QString *error, bool *unsupported)
{
    *unsupported = true;
    QSslSocket socket;
    socket.connectToHost(host, 4190);
    if (!socket.waitForConnected(8000)) {
        return false;
    }
    QString last;
    QStringList caps;
    if (!sieveRead(socket, &last, &caps)) {
        return false;
    }
    if (caps.join(QLatin1Char(' ')).contains(QLatin1String("\"STARTTLS\""), Qt::CaseInsensitive)) {
        if (!sieveSend(socket, "STARTTLS\r\n", &last)) {
            return false;
        }
        socket.startClientEncryption();
        if (!socket.waitForEncrypted(10000)) {
            return false;
        }
        caps.clear();
        if (!sieveRead(socket, &last, &caps)) {
            return false;
        }
    } else {
        // Mail never sends a password over a connection that isn't encrypted.
        return false;
    }
    if (!caps.join(QLatin1Char(' ')).contains(QLatin1String("vacation"), Qt::CaseInsensitive)) {
        return false;
    }
    const QByteArray plain = QByteArray("\0", 1) + user.toUtf8() + QByteArray("\0", 1) + password.toUtf8();
    if (!sieveSend(socket, "AUTHENTICATE \"PLAIN\" \"" + plain.toBase64() + "\"\r\n", &last)) {
        *unsupported = false;
        *error = MailEngine::tr("Your email provider didn't accept the sign-in for automatic replies.");
        return false;
    }
    QStringList scripts;
    if (!sieveSend(socket, "LISTSCRIPTS\r\n", &last, &scripts)) {
        return false;
    }
    for (const QString &line : std::as_const(scripts)) {
        if (line.endsWith(QLatin1String("ACTIVE"), Qt::CaseInsensitive) && !line.contains(sieveScriptName)) {
            return false;
        }
    }
    *unsupported = false;
    if (script.isEmpty()) {
        sieveSend(socket, "SETACTIVE \"\"\r\n", &last);
        sieveSend(socket, "DELETESCRIPT " + sieveQuoted(sieveScriptName) + "\r\n", &last);
    } else {
        const QByteArray put = "PUTSCRIPT " + sieveQuoted(sieveScriptName) + " {" + QByteArray::number(script.size()) + "+}\r\n" + script + "\r\n";
        if (!sieveSend(socket, put, &last) || !sieveSend(socket, "SETACTIVE " + sieveQuoted(sieveScriptName) + "\r\n", &last)) {
            *error = MailEngine::tr("Your email provider didn't save the automatic reply. %1").arg(last);
            return false;
        }
    }
    sieveSend(socket, "LOGOUT\r\n", &last);
    return true;
}

QByteArray vacationScript(const Account &account)
{
    QByteArray script = "require [\"vacation\", \"date\", \"relational\"];\r\n";
    QByteArray vacation = "vacation :days 1";
    if (!account.autoReplySubject.isEmpty()) {
        vacation += " :subject " + sieveQuoted(account.autoReplySubject);
    }
    vacation += " " + sieveQuoted(account.autoReplyMessage) + ";";
    if (account.autoReplyStart.isValid() && account.autoReplyEnd.isValid()) {
        script += "if allof (currentdate :value \"ge\" \"iso8601\" " + sieveQuoted(account.autoReplyStart.toUTC().toString(Qt::ISODate))
            + ", currentdate :value \"le\" \"iso8601\" " + sieveQuoted(account.autoReplyEnd.toUTC().toString(Qt::ISODate)) + ") {\r\n    "
            + vacation + "\r\n}\r\n";
    } else {
        script += vacation + "\r\n";
    }
    return script;
}
}

void MailEngine::saveAutoReply(const QString &accountId, const QVariantMap &settings)
{
    const Account *found = m_store.find(accountId);
    if (!found) {
        return;
    }
    const bool enabled = settings.value(QStringLiteral("enabled")).toBool();
    const QString message = settings.value(QStringLiteral("message")).toString().trimmed();
    const QDateTime start = settings.value(QStringLiteral("start")).toDateTime();
    const QDateTime end = settings.value(QStringLiteral("end")).toDateTime();
    if (found->auth != QLatin1String("microsoft")) {
        Account account = *found;
        // Turned on afresh: everyone gets one reply again.
        if (enabled && !account.autoReply) {
            QSettings().remove(QStringLiteral("autoReply/") + accountId);
        }
        account.autoReply = enabled;
        account.autoReplyMessage = message;
        account.autoReplyStart = start;
        account.autoReplyEnd = end;
        account.autoReplySubject = settings.value(QStringLiteral("subject")).toString().trimmed();
        account.autoReplyAudience = settings.value(QStringLiteral("audience"), QStringLiteral("all")).toString();
        m_store.update(account);
        if (account.auth != QLatin1String("password") || account.imapHost.isEmpty()) {
            Q_EMIT autoReplySaved(accountId, true, {}, false);
            return;
        }
        // Tried on the provider's ManageSieve first; Mail sends the replies
        // itself only where the provider can't.
        const QString host = account.imapHost;
        const QString user = account.user;
        const QString password = Session::instance().password(accountId);
        const QByteArray script = enabled && !message.isEmpty() ? vacationScript(account) : QByteArray();
        auto error = std::make_shared<QString>();
        auto unsupported = std::make_shared<bool>(true);
        auto done = std::make_shared<bool>(false);
        run([host, user, password, script, error, unsupported, done]() {
            *done = sieveVacation(host, user, password, script, error.get(), unsupported.get());
        }, [this, accountId, error, unsupported, done]() {
            QSettings().setValue(QStringLiteral("autoReplyOnServer/") + accountId, *done);
            if (!*done && !*unsupported && !error->isEmpty()) {
                Q_EMIT autoReplySaved(accountId, false, *error, false);
            } else {
                Q_EMIT autoReplySaved(accountId, true, {}, false);
            }
        });
        return;
    }
    const QString audience = settings.value(QStringLiteral("audience"), QStringLiteral("all")).toString();
    QJsonObject reply{
        {QStringLiteral("status"), !enabled ? QStringLiteral("disabled") : (start.isValid() && end.isValid()) ? QStringLiteral("scheduled") : QStringLiteral("alwaysEnabled")},
        {QStringLiteral("externalAudience"), audience == QLatin1String("all") ? QStringLiteral("all")
                                                 : audience == QLatin1String("contacts") ? QStringLiteral("contactsOnly") : QStringLiteral("none")},
        {QStringLiteral("internalReplyMessage"), htmlFromPlain(message)},
        {QStringLiteral("externalReplyMessage"), htmlFromPlain(message)},
    };
    if (enabled && start.isValid() && end.isValid()) {
        reply.insert(QStringLiteral("scheduledStartDateTime"), graphTime(start));
        reply.insert(QStringLiteral("scheduledEndDateTime"), graphTime(end));
    }
    const QByteArray patch = QJsonDocument(QJsonObject{{QStringLiteral("automaticRepliesSetting"), reply}}).toJson(QJsonDocument::Compact);
    const QString refresh = Session::instance().password(accountId);
    auto error = std::make_shared<QString>();
    auto consent = std::make_shared<bool>(false);
    run([refresh, patch, error, consent]() {
        QString token;
        if (!MicrosoftSignIn::settingsToken(refresh, &token, error.get(), consent.get())) {
            return;
        }
        graphMailbox(token, patch, error.get());
    }, [this, accountId, error, consent]() {
        if (*consent) {
            Q_EMIT autoReplySaved(accountId, false, tr("Sign in again to let Mail set automatic replies for this account."), true);
        } else if (!error->isEmpty()) {
            Q_EMIT autoReplySaved(accountId, false, tr("Microsoft didn't save it. %1").arg(*error), false);
        } else {
            Q_EMIT autoReplySaved(accountId, true, {}, false);
        }
    });
}

// Automatic replies Mail sends itself: once to each person while they are
// on, never to mailing lists, automatic senders or mail a rule moved away.
void MailEngine::sendAutoReplies(const QString &accountId, const QList<MessageRow> &arrived, const QSet<QString> &handled)
{
    const Account *account = m_store.find(accountId);
    if (!account || !account->autoReply || account->auth == QLatin1String("microsoft") || arrived.isEmpty()) {
        return;
    }
    // The provider's Sieve vacation sends them; sending here too would
    // answer everyone twice.
    if (QSettings().value(QStringLiteral("autoReplyOnServer/") + accountId, false).toBool()) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    if ((account->autoReplyStart.isValid() && now < account->autoReplyStart) || (account->autoReplyEnd.isValid() && now > account->autoReplyEnd)) {
        return;
    }
    static const QRegularExpression automatic(QStringLiteral("^(no-?reply|do-?not-?reply|mailer-daemon|postmaster|bounces?|notifications?)([+.-]|@)"),
                                              QRegularExpression::CaseInsensitiveOption);
    QSettings settings;
    const QString key = QStringLiteral("autoReply/") + accountId;
    QStringList answered = settings.value(key).toStringList();
    for (const MessageRow &r : arrived) {
        const QString address = r.fromAddress.toLower();
        if (address.isEmpty() || r.list || handled.contains(r.key()) || answered.contains(address)
            || address == account->email.toLower() || automatic.match(address).hasMatch()
            || r.date < now.addDays(-1)) {
            continue;
        }
        if (account->autoReplyAudience == QLatin1String("contacts") && PeopleEngine::instance()->list(QStringLiteral("all"), {}, address).isEmpty()) {
            continue;
        }
        Composer composer;
        composer.start({{QStringLiteral("accountId"), accountId}, {QStringLiteral("to"), QStringList{r.fromAddress}},
                        {QStringLiteral("subject"), account->autoReplySubject.isEmpty() ? tr("Automatic reply: %1").arg(r.subject) : account->autoReplySubject}});
        composer.setProperty("bodyText", account->autoReplyMessage);
        composer.setProperty("bodyHtml", account->autoReplyMessage.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        composer.setProperty("autoReply", true);
        if (composer.send()) {
            answered.append(address);
        }
    }
    settings.setValue(key, answered);
}

namespace
{
QString signaturesPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/signatures.json");
}
}

void MailEngine::loadSignatures()
{
    QFile file(signaturesPath());
    if (file.open(QIODevice::ReadOnly)) {
        m_signatures = QJsonDocument::fromJson(file.readAll()).array().toVariantList();
        return;
    }
    // Before named signatures, each account had one of its own: those
    // become signatures, named after the account and used as before.
    for (const Account &a : m_store.accounts()) {
        if (a.signature.trimmed().isEmpty()) {
            continue;
        }
        const QString id = AccountStore::newId();
        m_signatures.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), a.name},
                                        {QStringLiteral("html"), a.signature.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))}});
        Account updated = a;
        updated.signatureNew = id;
        updated.signatureReply = id;
        m_store.update(updated);
    }
    writeSignatures();
}

void MailEngine::writeSignatures() const
{
    QDir().mkpath(QFileInfo(signaturesPath()).absolutePath());
    QSaveFile file(signaturesPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonArray::fromVariantList(m_signatures)).toJson());
        file.commit();
    }
}

QString MailEngine::addSignature(const QString &name)
{
    const QString id = AccountStore::newId();
    m_signatures.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("html"), QString()}});
    writeSignatures();
    Q_EMIT signaturesChanged();
    return id;
}

void MailEngine::saveSignature(const QString &id, const QString &name, const QString &html)
{
    for (QVariant &v : m_signatures) {
        QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() == id) {
            m.insert(QStringLiteral("name"), name);
            m.insert(QStringLiteral("html"), html);
            v = m;
        }
    }
    writeSignatures();
    Q_EMIT signaturesChanged();
}

void MailEngine::removeSignature(const QString &id)
{
    m_signatures.erase(std::remove_if(m_signatures.begin(), m_signatures.end(), [&id](const QVariant &v) {
        return v.toMap().value(QStringLiteral("id")).toString() == id;
    }), m_signatures.end());
    for (const Account &a : m_store.accounts()) {
        if (a.signatureNew == id || a.signatureReply == id) {
            Account updated = a;
            if (updated.signatureNew == id) {
                updated.signatureNew.clear();
            }
            if (updated.signatureReply == id) {
                updated.signatureReply.clear();
            }
            m_store.update(updated);
        }
    }
    writeSignatures();
    Q_EMIT signaturesChanged();
    Q_EMIT accountsChanged();
}

QString MailEngine::signatureFor(const QString &accountId, bool reply) const
{
    const Account *a = m_store.find(accountId);
    if (!a) {
        return {};
    }
    const QString id = reply ? a->signatureReply : a->signatureNew;
    for (const QVariant &v : m_signatures) {
        const QVariantMap m = v.toMap();
        if (!id.isEmpty() && m.value(QStringLiteral("id")).toString() == id) {
            return m.value(QStringLiteral("html")).toString();
        }
    }
    return {};
}

void Transfer::setTitle(const QString &text, const QString &address)
{
    QMutexLocker locker(&lock);
    title = text;
    if (!address.isEmpty()) {
        account = address;
    }
}

bool Transfer::carryOn() const
{
    while (paused && !cancelled) {
        QThread::msleep(150);
    }
    return !cancelled;
}

QString MailEngine::transferStatus() const
{
    if (!m_transfer) {
        return {};
    }
    QMutexLocker locker(&m_transfer->lock);
    return m_transfer->title;
}

QString MailEngine::transferKind() const
{
    return m_transfer ? m_transfer->kind : QString();
}

QString MailEngine::transferAccount() const
{
    if (!m_transfer) {
        return {};
    }
    QMutexLocker locker(&m_transfer->lock);
    return m_transfer->account;
}

int MailEngine::transferDone() const
{
    return m_transfer ? m_transfer->done.load() : 0;
}

int MailEngine::transferTotal() const
{
    return m_transfer ? m_transfer->total.load() : 0;
}

bool MailEngine::transferPaused() const
{
    return m_transfer && m_transfer->paused;
}

void MailEngine::pauseTransfer(bool paused)
{
    if (m_transfer) {
        m_transfer->paused = paused;
        Q_EMIT transferChanged();
    }
}

void MailEngine::cancelTransfer()
{
    if (m_transfer) {
        m_transfer->cancelled = true;
        m_transfer->paused = false;
        Q_EMIT transferChanged();
    }
}

std::shared_ptr<Transfer> MailEngine::startTransfer(const QString &kind, const QString &title, const QString &account)
{
    if (m_transfer) {
        return {};
    }
    auto job = std::make_shared<Transfer>();
    job->kind = kind;
    job->title = title;
    job->account = account;
    m_transfer = job;
    m_transferTick.start();
    Q_EMIT transferChanged();
    return job;
}

void MailEngine::finishTransfer(bool ok, const QString &message)
{
    m_transfer.reset();
    m_transferTick.stop();
    Q_EMIT transferChanged();
    Q_EMIT transferFinished(ok, message);
}

namespace
{
// The folder named under parent (empty for the top), made if it isn't there;
// its full name, or empty when the server wouldn't make it.
QString ensureFolder(CamelStore *store, const QString &parent, const QString &name, GError **error)
{
    CamelFolderInfo *top = camel_store_get_folder_info_sync(store, parent.isEmpty() ? nullptr : parent.toUtf8().constData(),
                                                            CamelStoreGetFolderInfoFlags(0), nullptr, nullptr);
    QString found;
    for (CamelFolderInfo *fi = parent.isEmpty() ? top : (top ? top->child : nullptr); fi; fi = fi->next) {
        if (QString::fromUtf8(fi->display_name).compare(name, Qt::CaseInsensitive) == 0) {
            found = QString::fromUtf8(fi->full_name);
            break;
        }
    }
    if (top) {
        camel_folder_info_free(top);
    }
    if (!found.isEmpty()) {
        return found;
    }
    CamelFolderInfo *made = camel_store_create_folder_sync(store, parent.isEmpty() ? nullptr : parent.toUtf8().constData(), name.toUtf8().constData(), nullptr, error);
    if (!made) {
        return {};
    }
    found = QString::fromUtf8(made->full_name);
    camel_folder_info_free(made);
    return found;
}

bool appendMessage(CamelFolder *folder, CamelMimeMessage *message)
{
    CamelMessageInfo *info = camel_message_info_new(nullptr);
    camel_message_info_set_flags(info, CAMEL_MESSAGE_SEEN, CAMEL_MESSAGE_SEEN);
    const bool ok = camel_folder_append_message_sync(folder, message, info, nullptr, nullptr, nullptr);
    g_object_unref(info);
    return ok;
}

// A message kept as a file of its own: an .eml file, or one message of a
// Maildir folder.
bool appendFile(CamelFolder *folder, const QString &path)
{
    CamelStream *stream = camel_stream_fs_new_with_name(QFile::encodeName(path).constData(), O_RDONLY, 0, nullptr);
    if (!stream) {
        return false;
    }
    CamelMimeMessage *message = camel_mime_message_new();
    const bool ok = camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr)
        && appendMessage(folder, message);
    g_object_unref(stream);
    g_object_unref(message);
    return ok;
}

// Each message of an mbox file into folder, counted on the transfer and
// stopping when it is cancelled; how many went in.
int appendMbox(CamelFolder *folder, const QString &path, Transfer &job)
{
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    CamelMimeParser *parser = camel_mime_parser_new();
    camel_mime_parser_scan_from(parser, TRUE);
    camel_mime_parser_init_with_fd(parser, fd);
    int count = 0;
    while (job.carryOn() && camel_mime_parser_step(parser, nullptr, nullptr) == CAMEL_MIME_PARSER_STATE_FROM) {
        CamelMimeMessage *message = camel_mime_message_new();
        if (!camel_mime_part_construct_from_parser_sync(CAMEL_MIME_PART(message), parser, nullptr, nullptr)) {
            g_object_unref(message);
            break;
        }
        if (appendMessage(folder, message)) {
            ++count;
        }
        ++job.done;
        g_object_unref(message);
        camel_mime_parser_step(parser, nullptr, nullptr);
    }
    g_object_unref(parser);
    return count;
}

// How many messages an mbox file holds, by its "From " lines, so progress
// has a total before the first is imported.
int countMbox(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    int count = 0;
    QByteArray carry("\n");
    while (!file.atEnd()) {
        const QByteArray chunk = carry + file.read(1 << 20);
        count += int(chunk.count("\nFrom "));
        carry = chunk.right(5);
    }
    return count;
}

bool startsWithFrom(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(5) == "From ";
}

bool isMaildir(const QString &dir)
{
    return QFileInfo(dir + QStringLiteral("/cur")).isDir() && QFileInfo(dir + QStringLiteral("/new")).isDir();
}

QStringList maildirFiles(const QString &dir)
{
    QStringList out;
    for (const QString &sub : {QStringLiteral("/cur"), QStringLiteral("/new")}) {
        for (const QFileInfo &fi : QDir(dir + sub).entryInfoList(QDir::Files, QDir::Name)) {
            out << fi.absoluteFilePath();
        }
    }
    return out;
}

// Something to import, and the folders under Imported it goes into.
struct ImportSource {
    enum Kind { Mbox, Eml, Maildir };
    Kind kind = Mbox;
    QString path;
    QStringList folder;
    // What the progress row says is being imported.
    QString label;
};

// A folder name as a server takes it: no separators.
QString folderPart(QString name)
{
    name.replace(QLatin1Char('/'), QLatin1Char('-'));
    return name.trimmed().isEmpty() ? MailEngine::tr("Folder") : name.trimmed();
}

void collect(const QString &path, const QStringList &folder, QList<ImportSource> *out, QList<QPair<QString, QStringList>> *psts);

void collectFile(const QString &path, const QStringList &folder, QList<ImportSource> *out, QList<QPair<QString, QStringList>> *psts)
{
    const QFileInfo fi(path);
    const QString suffix = fi.suffix().toLower();
    if (fi.size() == 0) {
        return;
    }
    if (suffix == QLatin1String("eml")) {
        out->append(ImportSource{ImportSource::Eml, path, folder, fi.fileName()});
    } else if (suffix == QLatin1String("pst") || suffix == QLatin1String("ost")) {
        psts->append(qMakePair(path, folder + QStringList{folderPart(fi.completeBaseName())}));
    } else if (suffix == QLatin1String("mbox") || suffix == QLatin1String("mbx")) {
        out->append(ImportSource{ImportSource::Mbox, path, folder + QStringList{folderPart(fi.completeBaseName())}, fi.fileName()});
    } else if (startsWithFrom(path)) {
        // Thunderbird's folders are mbox files with no extension at all.
        out->append(ImportSource{ImportSource::Mbox, path, folder + QStringList{folderPart(fi.fileName())}, fi.fileName()});
    }
}

// A folder picked to import, a Thunderbird account's folder or Evolution's
// mail: mbox, eml and pst files in it and in folders inside it, Thunderbird's
// ".sbd" subfolders and Maildir folders (Evolution's own, with its
// subfolders beside it as ".Name.Child").
void collect(const QString &path, const QStringList &folder, QList<ImportSource> *out, QList<QPair<QString, QStringList>> *psts)
{
    if (!QFileInfo(path).isDir()) {
        collectFile(path, folder, out, psts);
        return;
    }
    const bool maildir = isMaildir(path);
    const QFileInfoList entries = QDir(path).entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
    bool plusPlus = false;
    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (fi.isDir() && name.startsWith(QLatin1Char('.')) && isMaildir(fi.absoluteFilePath())) {
            plusPlus = true;
            QStringList parts;
            for (QString part : name.mid(1).split(QLatin1Char('.'), Qt::SkipEmptyParts)) {
                parts << folderPart(part.replace(QStringLiteral("_2E"), QStringLiteral(".")));
            }
            out->append(ImportSource{ImportSource::Maildir, fi.absoluteFilePath(), folder + parts, parts.isEmpty() ? name : parts.last()});
        }
    }
    if (maildir) {
        // A Maildir++ store keeps its Inbox in the top folder.
        const QStringList at = plusPlus ? folder + QStringList{MailEngine::tr("Inbox")} : folder;
        out->append(ImportSource{ImportSource::Maildir, path, at, at.isEmpty() ? QFileInfo(path).fileName() : at.last()});
    }
    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (name.startsWith(QLatin1Char('.'))) {
            continue;
        }
        if (fi.isDir()) {
            if (maildir && (name == QLatin1String("cur") || name == QLatin1String("new") || name == QLatin1String("tmp"))) {
                continue;
            }
            const QString part = name.endsWith(QLatin1String(".sbd")) ? name.chopped(4) : name;
            collect(fi.absoluteFilePath(), folder + QStringList{folderPart(part)}, out, psts);
        } else {
            collectFile(fi.absoluteFilePath(), folder, out, psts);
        }
    }
}

// Everything to import from these files and folders, with each Outlook
// file opened by readpst into a folder that lives in temps until the import
// is done. When label is set, the progress row names that throughout.
QList<ImportSource> gather(const QList<QPair<QString, QStringList>> &roots, const QString &label, QList<std::shared_ptr<QTemporaryDir>> &temps,
                           Transfer &job, QString *error)
{
    QList<ImportSource> out;
    QList<QPair<QString, QStringList>> psts;
    for (const auto &[path, folder] : roots) {
        collect(path, folder, &out, &psts);
    }
    for (const auto &[path, folder] : std::as_const(psts)) {
        if (!job.carryOn()) {
            break;
        }
        const QString name = QFileInfo(path).fileName();
        job.setTitle(MailEngine::tr("Reading %1").arg(label.isEmpty() ? name : label));
        auto dir = std::make_shared<QTemporaryDir>();
        QProcess readpst;
        readpst.start(QStringLiteral("readpst"), {QStringLiteral("-q"), QStringLiteral("-r"), QStringLiteral("-o"), dir->path(), path});
        if (!readpst.waitForFinished(-1) || readpst.exitCode() != 0) {
            *error = MailEngine::tr("%1 couldn't be read. It may be damaged, or protected by a password.").arg(name);
            continue;
        }
        temps << dir;
        // readpst makes a folder per Outlook folder, each with an "mbox"
        // file; the same folders go under Imported.
        QDirIterator it(dir->path(), {QStringLiteral("mbox")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString mbox = it.next();
            QStringList parts = folder;
            for (const QString &part : QDir(dir->path()).relativeFilePath(QFileInfo(mbox).absolutePath()).split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
                if (part != QLatin1String(".")) {
                    parts << folderPart(part);
                }
            }
            out.append(ImportSource{ImportSource::Mbox, mbox, parts, name});
        }
    }
    if (!label.isEmpty()) {
        for (ImportSource &s : out) {
            s.label = label;
        }
    }
    return out;
}

int countOf(const QList<ImportSource> &sources)
{
    int total = 0;
    for (const ImportSource &s : sources) {
        switch (s.kind) {
        case ImportSource::Mbox:
            total += countMbox(s.path);
            break;
        case ImportSource::Eml:
            ++total;
            break;
        case ImportSource::Maildir:
            total += int(maildirFiles(s.path).size());
            break;
        }
    }
    return total;
}

// The sources into the account's Imported folder, their folders made
// inside it as they come; how many messages went in.
int importSources(CamelStore *store, const QString &importedName, const QList<ImportSource> &sources, Transfer &job, QString *error)
{
    if (sources.isEmpty()) {
        return 0;
    }
    GError *gerror = nullptr;
    const QString top = ensureFolder(store, {}, importedName, &gerror);
    if (top.isEmpty()) {
        *error = MailEngine::plainError(gerror, MailEngine::tr("The Imported folder couldn't be made. Try again in a moment."));
        g_clear_error(&gerror);
        return 0;
    }
    QHash<QString, QString> made;
    int count = 0;
    for (const ImportSource &s : sources) {
        if (!job.carryOn()) {
            break;
        }
        job.setTitle(MailEngine::tr("Importing %1").arg(s.label));
        QString full = top;
        for (int i = 0; i < s.folder.size() && !full.isEmpty(); ++i) {
            const QString key = s.folder.mid(0, i + 1).join(QChar(0x1f));
            if (!made.contains(key)) {
                made.insert(key, ensureFolder(store, full, s.folder.at(i), nullptr));
            }
            full = made.value(key);
        }
        CamelFolder *folder = full.isEmpty() ? nullptr : camel_store_get_folder_sync(store, full.toUtf8().constData(), CamelStoreGetFolderFlags(0), nullptr, nullptr);
        if (!folder) {
            *error = MailEngine::tr("A folder for %1 couldn't be made on the server.").arg(s.folder.isEmpty() ? s.label : s.folder.last());
            continue;
        }
        switch (s.kind) {
        case ImportSource::Mbox:
            count += appendMbox(folder, s.path, job);
            break;
        case ImportSource::Eml:
            if (appendFile(folder, s.path)) {
                ++count;
            }
            ++job.done;
            break;
        case ImportSource::Maildir:
            for (const QString &file : maildirFiles(s.path)) {
                if (!job.carryOn()) {
                    break;
                }
                if (appendFile(folder, file)) {
                    ++count;
                }
                ++job.done;
            }
            break;
        }
        g_object_unref(folder);
    }
    return count;
}

// The folder's messages as an mbox file, counted on the transfer; how many
// went out, or -1 when the file couldn't be written.
int writeMbox(CamelFolder *f, const QString &path, Transfer &job)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        return -1;
    }
    int count = 0;
    GPtrArray *uids = camel_folder_get_uids(f);
    for (guint i = 0; i < uids->len && job.carryOn(); ++i) {
        ++job.done;
        CamelMimeMessage *message = camel_folder_get_message_sync(f, static_cast<const char *>(uids->pdata[i]), nullptr, nullptr);
        if (!message) {
            continue;
        }
        GOutputStream *mem = g_memory_output_stream_new_resizable();
        camel_data_wrapper_write_to_output_stream_sync(CAMEL_DATA_WRAPPER(message), mem, nullptr, nullptr);
        g_output_stream_close(mem, nullptr, nullptr);
        QByteArray bytes(static_cast<const char *>(g_memory_output_stream_get_data(G_MEMORY_OUTPUT_STREAM(mem))),
                         qsizetype(g_memory_output_stream_get_data_size(G_MEMORY_OUTPUT_STREAM(mem))));
        g_object_unref(mem);
        // mbox: a "From " line before each message, and lines in it that
        // start "From " quoted with ">".
        bytes.replace("\nFrom ", "\n>From ");
        if (bytes.startsWith("From ")) {
            bytes.prepend('>');
        }
        gchar *from = camel_mime_message_build_mbox_from(message);
        out.write(from);
        g_free(from);
        out.write(bytes);
        if (!bytes.endsWith('\n')) {
            out.write("\n");
        }
        out.write("\n");
        g_object_unref(message);
        ++count;
    }
    camel_folder_free_uids(f, uids);
    return count;
}

// Where Thunderbird keeps each account's mail, whichever way it was
// installed: one folder per account under Mail (POP and Local Folders) or
// ImapMail.
QStringList thunderbirdAccounts()
{
    const QString home = QDir::homePath();
    QStringList out;
    for (const QString &base : {home + QStringLiteral("/.thunderbird"),
                                home + QStringLiteral("/.var/app/org.mozilla.Thunderbird/.thunderbird"),
                                home + QStringLiteral("/.var/app/net.thunderbird.Thunderbird/.thunderbird"),
                                home + QStringLiteral("/snap/thunderbird/common/.thunderbird")}) {
        for (const QFileInfo &profile : QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const QString &kind : {QStringLiteral("/Mail"), QStringLiteral("/ImapMail")}) {
                for (const QFileInfo &account : QDir(profile.absoluteFilePath() + kind).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    out << account.absoluteFilePath();
                }
            }
        }
    }
    return out;
}

QStringList evolutionStores()
{
    const QString home = QDir::homePath();
    QStringList out;
    for (const QString &dir : {home + QStringLiteral("/.local/share/evolution/mail/local"),
                               home + QStringLiteral("/.var/app/org.gnome.Evolution/data/evolution/mail/local")}) {
        if (isMaildir(dir)) {
            out << dir;
        }
    }
    return out;
}

// Whether any of these holds a message, without reading them all.
bool holdsMail(const QStringList &dirs)
{
    for (const QString &dir : dirs) {
        QDirIterator it(dir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo fi(it.nextFileInfo());
            const QString parent = fi.dir().dirName();
            if (fi.size() > 0 && (parent == QLatin1String("cur") || parent == QLatin1String("new") || startsWithFrom(fi.absoluteFilePath()))) {
                return true;
            }
        }
    }
    return false;
}

// What a backup holds, and what it is called inside the archive.
const QString backupFormat = QStringLiteral("wildos-mail-backup");

// Settings that name this PC's accounts, folders or windows, or only
// count things here: not carried to another PC by a backup.
bool settingStaysHere(const QString &key)
{
    static const QStringList here = {
        QStringLiteral("mail/folder"), QStringLiteral("mail/folderAccount"), QStringLiteral("calendar/holidaysUid"),
        QStringLiteral("privacy/photosCleaned"),
    };
    const QString lower = key.toLower();
    return here.contains(key) || key.startsWith(QLatin1String("Window/")) || key.startsWith(QLatin1String("trackersCounted/"))
        || lower.contains(QLatin1String("password")) || lower.contains(QLatin1String("token")) || lower.contains(QLatin1String("secret"));
}

bool writeJson(const QString &path, const QJsonDocument &doc)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(doc.toJson()) >= 0;
}

QJsonDocument readJson(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()) : QJsonDocument();
}
}

void MailEngine::importMail(const QString &accountId, const QList<QUrl> &files)
{
    QList<QPair<QString, QStringList>> roots;
    for (const QUrl &url : files) {
        const QFileInfo fi(url.toLocalFile());
        // A folder picked keeps its own name as the top folder inside Imported.
        roots.append(qMakePair(fi.absoluteFilePath(), fi.isDir() ? QStringList{folderPart(fi.fileName())} : QStringList{}));
    }
    const QString label = files.size() == 1 && QFileInfo(files.first().toLocalFile()).isDir() ? QFileInfo(files.first().toLocalFile()).fileName() : QString();
    importRoots(accountId, roots, label);
}

QVariantList MailEngine::mailApps() const
{
    QVariantList apps;
    if (holdsMail(thunderbirdAccounts())) {
        apps << QVariantMap{{QStringLiteral("id"), QStringLiteral("thunderbird")}, {QStringLiteral("name"), QStringLiteral("Thunderbird")}};
    }
    if (holdsMail(evolutionStores())) {
        apps << QVariantMap{{QStringLiteral("id"), QStringLiteral("evolution")}, {QStringLiteral("name"), QStringLiteral("Evolution")}};
    }
    return apps;
}

void MailEngine::importApp(const QString &accountId, const QString &appId)
{
    QList<QPair<QString, QStringList>> roots;
    QString name;
    if (appId == QLatin1String("thunderbird")) {
        name = QStringLiteral("Thunderbird");
        for (const QString &dir : thunderbirdAccounts()) {
            roots.append(qMakePair(dir, QStringList{name, folderPart(QFileInfo(dir).fileName())}));
        }
    } else if (appId == QLatin1String("evolution")) {
        name = QStringLiteral("Evolution");
        for (const QString &dir : evolutionStores()) {
            roots.append(qMakePair(dir, QStringList{name}));
        }
    }
    importRoots(accountId, roots, name);
}

void MailEngine::importRoots(const QString &accountId, const QList<QPair<QString, QStringList>> &roots, const QString &label)
{
    const Account *account = m_store.find(accountId);
    CamelStore *store = nullptr;
    {
        QMutexLocker lock(&m_folderLock);
        store = m_live.value(accountId).store;
    }
    if (!account || !store || roots.isEmpty()) {
        return;
    }
    auto job = startTransfer(QStringLiteral("import"), label.isEmpty() ? tr("Getting ready to import") : tr("Importing %1").arg(label), account->email);
    if (!job) {
        return;
    }
    g_object_ref(store);
    auto count = std::make_shared<int>(0);
    auto error = std::make_shared<QString>();
    const QString importedName = tr("Imported");
    run([store, roots, label, job, count, error, importedName]() {
        QList<std::shared_ptr<QTemporaryDir>> temps;
        const QList<ImportSource> sources = gather(roots, label, temps, *job, error.get());
        job->total = countOf(sources);
        *count = importSources(store, importedName, sources, *job, error.get());
        g_object_unref(store);
    }, [this, accountId, job, count, error]() {
        listFolders(accountId);
        if (job->cancelled) {
            finishTransfer(true, *count == 1 ? tr("Import stopped. 1 message went into the Imported folder.")
                                             : tr("Import stopped. %1 messages went into the Imported folder.").arg(*count));
        } else if (*count == 0) {
            finishTransfer(false, error->isEmpty() ? tr("No messages were found to import.") : *error);
        } else {
            const QString done = *count == 1 ? tr("Imported 1 message into the Imported folder.") : tr("Imported %1 messages into the Imported folder.").arg(*count);
            finishTransfer(true, error->isEmpty() ? done : done + QLatin1Char(' ') + *error);
        }
    });
}

void MailEngine::exportMail(const QVariantMap &choice, const QUrl &folder)
{
    struct Part {
        QString accountId;
        QString email;
        QStringList folders;
    };
    QList<Part> parts;
    for (const Account &a : m_store.accounts()) {
        if (!choice.contains(a.id) || !m_live.contains(a.id)) {
            continue;
        }
        const QStringList chosen = choice.value(a.id).toStringList();
        Part part{a.id, a.email, {}};
        for (const FolderEntry &f : m_live.value(a.id).folders) {
            if (f.role != QLatin1String("outbox") && (chosen.isEmpty() || chosen.contains(f.fullName))) {
                part.folders << f.fullName;
            }
        }
        if (!part.folders.isEmpty()) {
            parts << part;
        }
    }
    if (parts.isEmpty()) {
        return;
    }
    const QString dir = folder.toLocalFile();
    auto job = startTransfer(QStringLiteral("export"), tr("Getting ready to export"), parts.size() == 1 ? parts.first().email : QString());
    if (!job) {
        return;
    }
    auto count = std::make_shared<int>(0);
    auto error = std::make_shared<QString>();
    run([this, parts, dir, job, count, error]() {
        // Every folder opened first, so the total is known before any is
        // written.
        QList<QPair<CamelFolder *, QString>> open;
        for (const Part &part : parts) {
            for (const QString &full : part.folders) {
                GError *gerror = nullptr;
                if (CamelFolder *f = folderSync(part.accountId, full, &gerror)) {
                    job->total += int(camel_folder_get_message_count(f));
                    open.append(qMakePair(f, part.email + QLatin1Char('/') + full));
                }
                g_clear_error(&gerror);
            }
        }
        for (const auto &[f, name] : std::as_const(open)) {
            if (job->carryOn() && error->isEmpty()) {
                job->setTitle(tr("Exporting %1").arg(name.section(QLatin1Char('/'), -1)), name.section(QLatin1Char('/'), 0, 0));
                const int n = writeMbox(f, dir + QLatin1Char('/') + name + QStringLiteral(".mbox"), *job);
                if (n < 0) {
                    *error = tr("Mail couldn't write to %1.").arg(dir);
                } else {
                    *count += n;
                }
            }
            g_object_unref(f);
        }
    }, [this, job, count, error, dir]() {
        if (!error->isEmpty()) {
            finishTransfer(false, *error);
        } else if (job->cancelled) {
            finishTransfer(true, tr("Export stopped. %1 messages were saved to %2.").arg(*count).arg(dir));
        } else {
            finishTransfer(true, *count == 1 ? tr("Exported 1 message to %1.").arg(dir) : tr("Exported %1 messages to %2.").arg(*count).arg(dir));
        }
    });
}

void MailEngine::backUp(const QUrl &file)
{
    QString path = file.toLocalFile();
    if (!path.endsWith(QLatin1String(".tar.gz")) && !path.endsWith(QLatin1String(".tgz"))) {
        path += QStringLiteral(".tar.gz");
    }
    // Accounts as accounts.json keeps them: addresses and servers, never a
    // password or sign-in token, which live only in the password store.
    QJsonArray accounts;
    QList<QPair<QString, QString>> mailboxes;
    for (const Account &a : m_store.accounts()) {
        accounts.append(QJsonObject::fromVariantMap(a.toMap()));
        if (m_live.contains(a.id)) {
            for (const FolderEntry &f : m_live.value(a.id).folders) {
                if (f.role != QLatin1String("outbox")) {
                    mailboxes.append(qMakePair(a.id, f.fullName));
                }
            }
        }
    }
    QSettings current;
    current.sync();
    QVariantMap settings;
    for (const QString &key : current.allKeys()) {
        if (!settingStaysHere(key)) {
            settings.insert(key, current.value(key));
        }
    }
    QHash<QString, QString> emails;
    for (const Account &a : m_store.accounts()) {
        emails.insert(a.id, a.email);
    }
    const QJsonDocument rules(QJsonArray::fromVariantList(m_rules));
    const QJsonDocument signatures(QJsonArray::fromVariantList(m_signatures));
    auto job = startTransfer(QStringLiteral("backup"), tr("Backing up contacts and calendars"), QString());
    if (!job) {
        return;
    }
    auto count = std::make_shared<int>(0);
    auto error = std::make_shared<QString>();
    auto notes = std::make_shared<QStringList>();
    run([this, path, accounts, mailboxes, settings, emails, rules, signatures, job, count, error, notes]() {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QLatin1Char('/') + backupFormat;
        QDir().mkpath(root + QStringLiteral("/mail"));
        writeJson(root + QStringLiteral("/manifest.json"), QJsonDocument(QJsonObject{
            {QStringLiteral("format"), backupFormat},
            {QStringLiteral("version"), 1},
            {QStringLiteral("created"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        }));
        writeJson(root + QStringLiteral("/accounts.json"), QJsonDocument(accounts));
        writeJson(root + QStringLiteral("/rules.json"), rules);
        writeJson(root + QStringLiteral("/signatures.json"), signatures);
        {
            QSettings out(root + QStringLiteral("/settings.conf"), QSettings::IniFormat);
            for (auto it = settings.cbegin(); it != settings.cend(); ++it) {
                out.setValue(it.key(), it.value());
            }
        }
        QString why;
        if (PeopleEngine::writeVcf(root + QStringLiteral("/contacts.vcf"), &why) < 0) {
            *notes << tr("Contacts weren't backed up. %1").arg(why);
        }
        if (CalendarEngine::writeAll(root + QStringLiteral("/calendars"), &why) < 0) {
            *notes << tr("Calendars weren't backed up. %1").arg(why);
        }
        QList<QPair<CamelFolder *, QString>> open;
        for (const auto &[accountId, full] : mailboxes) {
            GError *gerror = nullptr;
            if (CamelFolder *f = folderSync(accountId, full, &gerror)) {
                job->total += int(camel_folder_get_message_count(f));
                open.append(qMakePair(f, emails.value(accountId) + QLatin1Char('/') + full));
            }
            g_clear_error(&gerror);
        }
        for (const auto &[f, name] : std::as_const(open)) {
            if (job->carryOn() && error->isEmpty()) {
                job->setTitle(tr("Backing up %1").arg(name.section(QLatin1Char('/'), 0, 0)), name.section(QLatin1Char('/'), 0, 0));
                const int n = writeMbox(f, root + QStringLiteral("/mail/") + name + QStringLiteral(".mbox"), *job);
                if (n < 0) {
                    *error = tr("The backup couldn't be put together. Is there space on this PC?");
                } else {
                    *count += n;
                }
            }
            g_object_unref(f);
        }
        if (job->cancelled || !error->isEmpty()) {
            return;
        }
        job->setTitle(tr("Saving the backup"));
        // Written beside the file chosen, then renamed over it, so a backup
        // that fails half way never replaces a good one.
        const QString partial = path + QStringLiteral(".part");
        QProcess tar;
        tar.start(QStringLiteral("tar"), {QStringLiteral("-czf"), partial, QStringLiteral("-C"), tmp.path(), backupFormat});
        if (!tar.waitForFinished(-1) || tar.exitCode() != 0) {
            QFile::remove(partial);
            *error = tr("The backup couldn't be saved to %1.").arg(QFileInfo(path).absolutePath());
            return;
        }
        // It holds private mail: only this account can read it.
        QFile::setPermissions(partial, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QFile::remove(path);
        if (!QFile::rename(partial, path)) {
            QFile::remove(partial);
            *error = tr("The backup couldn't be saved to %1.").arg(QFileInfo(path).absolutePath());
        }
    }, [this, path, job, count, error, notes]() {
        if (!error->isEmpty()) {
            finishTransfer(false, *error);
        } else if (job->cancelled) {
            finishTransfer(true, tr("Backup stopped. Nothing was saved."));
        } else {
            QStringList words{*count == 1 ? tr("Backed up 1 message, your contacts, calendars and settings to %1.").arg(path)
                                          : tr("Backed up %1 messages, your contacts, calendars and settings to %2.").arg(*count).arg(path)};
            finishTransfer(notes->isEmpty(), (words + *notes).join(QLatin1Char(' ')));
        }
    });
}

void MailEngine::restoreSettings(const QString &root, QStringList *notes)
{
    // The backup's account ids are another PC's; addresses tie them to the
    // accounts here.
    QHash<QString, QString> idHere;
    QHash<QString, QVariantMap> backedUp;
    for (const QJsonValue &v : readJson(root + QStringLiteral("/accounts.json")).array()) {
        const QVariantMap a = v.toObject().toVariantMap();
        const QString email = a.value(QStringLiteral("email")).toString().toLower();
        for (const Account &here : m_store.accounts()) {
            if (here.email.toLower() == email) {
                idHere.insert(a.value(QStringLiteral("id")).toString(), here.id);
                backedUp.insert(here.id, a);
            }
        }
    }

    QSet<QString> signatureIds;
    for (const QVariant &v : std::as_const(m_signatures)) {
        signatureIds.insert(v.toMap().value(QStringLiteral("id")).toString());
    }
    bool signaturesAdded = false;
    for (const QVariant &v : readJson(root + QStringLiteral("/signatures.json")).array().toVariantList()) {
        const QString id = v.toMap().value(QStringLiteral("id")).toString();
        if (!id.isEmpty() && !signatureIds.contains(id)) {
            m_signatures.append(v);
            signatureIds.insert(id);
            signaturesAdded = true;
        }
    }
    if (signaturesAdded) {
        writeSignatures();
        Q_EMIT signaturesChanged();
    }
    // An account with no signature chosen takes the one it had.
    for (auto it = backedUp.cbegin(); it != backedUp.cend(); ++it) {
        const Account *here = m_store.find(it.key());
        if (!here) {
            continue;
        }
        Account updated = *here;
        const QString forNew = it.value().value(QStringLiteral("signatureNew")).toString();
        const QString forReply = it.value().value(QStringLiteral("signatureReply")).toString();
        if (updated.signatureNew.isEmpty() && signatureIds.contains(forNew)) {
            updated.signatureNew = forNew;
        }
        if (updated.signatureReply.isEmpty() && signatureIds.contains(forReply)) {
            updated.signatureReply = forReply;
        }
        if (updated.signatureNew != here->signatureNew || updated.signatureReply != here->signatureReply) {
            m_store.update(updated);
            Q_EMIT accountsChanged();
        }
    }

    QSet<QString> ruleIds;
    for (const QVariant &v : std::as_const(m_rules)) {
        ruleIds.insert(v.toMap().value(QStringLiteral("id")).toString());
    }
    QVariantList rules = m_rules;
    int skippedRules = 0;
    for (const QVariant &v : readJson(root + QStringLiteral("/rules.json")).array().toVariantList()) {
        QVariantMap rule = v.toMap();
        const QString accountId = idHere.value(rule.value(QStringLiteral("accountId")).toString());
        if (accountId.isEmpty()) {
            ++skippedRules;
            continue;
        }
        if (ruleIds.contains(rule.value(QStringLiteral("id")).toString())) {
            continue;
        }
        rule.insert(QStringLiteral("accountId"), accountId);
        rules.append(rule);
    }
    if (rules.size() != m_rules.size()) {
        setRules(rules);
    }
    if (skippedRules > 0) {
        *notes << (skippedRules == 1 ? tr("1 rule was left out, as its account isn't on this PC.")
                                     : tr("%1 rules were left out, as their accounts aren't on this PC.").arg(skippedRules));
    }

    const QString settingsFile = root + QStringLiteral("/settings.conf");
    if (QFile::exists(settingsFile)) {
        const QSettings from(settingsFile, QSettings::IniFormat);
        QSettings to;
        for (const QString &key : from.allKeys()) {
            if (settingStaysHere(key)) {
                continue;
            }
            if (key == QLatin1String("mail/defaultAccount")) {
                const QString id = idHere.value(from.value(key).toString());
                if (!id.isEmpty()) {
                    to.setValue(key, id);
                }
            } else if (key == QLatin1String("people/emptyGroups")) {
                QStringList groups = to.value(key).toStringList();
                for (const QString &g : from.value(key).toStringList()) {
                    if (!groups.contains(g, Qt::CaseInsensitive)) {
                        groups << g;
                    }
                }
                to.setValue(key, groups);
            } else {
                to.setValue(key, from.value(key));
            }
        }
        Q_EMIT accountsChanged();
    }
}

void MailEngine::restore(const QUrl &file)
{
    const QString path = file.toLocalFile();
    auto job = startTransfer(QStringLiteral("restore"), tr("Opening %1").arg(QFileInfo(path).fileName()), QString());
    if (!job) {
        return;
    }
    auto tmp = std::make_shared<QTemporaryDir>();
    auto error = std::make_shared<QString>();
    run([path, tmp, error]() {
        QProcess tar;
        tar.start(QStringLiteral("tar"), {QStringLiteral("-xzf"), path, QStringLiteral("-C"), tmp->path(), QStringLiteral("--no-same-owner"),
                                          QStringLiteral("--no-same-permissions"), backupFormat});
        if (!tar.waitForFinished(-1) || tar.exitCode() != 0) {
            *error = tr("That file isn't a Mail backup, or it is damaged.");
        }
    }, [this, job, tmp, error]() {
        const QString root = tmp->path() + QLatin1Char('/') + backupFormat;
        if (error->isEmpty() && readJson(root + QStringLiteral("/manifest.json")).object().value(QStringLiteral("format")).toString() != backupFormat) {
            *error = tr("That file isn't a Mail backup, or it is damaged.");
        }
        if (!error->isEmpty()) {
            finishTransfer(false, *error);
            return;
        }
        auto notes = std::make_shared<QStringList>();
        restoreSettings(root, notes.get());

        // Mail goes back into the account with the same address, if it is
        // here; a backup never adds accounts, which need signing in to.
        struct Target {
            QString accountId;
            QString email;
            QString dir;
            CamelStore *store;
        };
        QList<Target> targets;
        for (const QFileInfo &fi : QDir(root + QStringLiteral("/mail")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const Account *here = nullptr;
            for (const Account &a : m_store.accounts()) {
                if (a.email.compare(fi.fileName(), Qt::CaseInsensitive) == 0) {
                    here = &a;
                }
            }
            CamelStore *store = nullptr;
            if (here) {
                QMutexLocker lock(&m_folderLock);
                store = m_live.value(here->id).store;
            }
            if (!store) {
                *notes << tr("Mail for %1 was left out. Add that account, then restore again to bring its mail back.").arg(fi.fileName());
                continue;
            }
            g_object_ref(store);
            targets.append(Target{here->id, here->email, fi.absoluteFilePath(), store});
        }
        const QString book = PeopleEngine::instance()->defaultBook();
        const QString calendar = CalendarEngine::instance()->defaultCalendar();
        const QString importedName = tr("Imported");
        auto messages = std::make_shared<int>(0);
        auto contacts = std::make_shared<int>(0);
        auto events = std::make_shared<int>(0);
        job->setTitle(tr("Restoring contacts and calendars"));
        run([root, tmp, targets, book, calendar, importedName, job, messages, contacts, events, notes]() {
            QString why;
            if (QFile::exists(root + QStringLiteral("/contacts.vcf"))) {
                *contacts = PeopleEngine::readVcf(root + QStringLiteral("/contacts.vcf"), book, &why);
                if (*contacts < 0) {
                    *notes << tr("Contacts weren't restored. %1").arg(why);
                    *contacts = 0;
                }
            }
            for (const QFileInfo &fi : QDir(root + QStringLiteral("/calendars")).entryInfoList({QStringLiteral("*.ics")}, QDir::Files, QDir::Name)) {
                const int n = CalendarEngine::readInto(fi.absoluteFilePath(), fi.completeBaseName(), calendar, &why);
                if (n < 0) {
                    *notes << tr("Events from %1 weren't restored. %2").arg(fi.completeBaseName(), why);
                } else {
                    *events += n;
                }
            }
            QList<QList<ImportSource>> perAccount;
            QList<std::shared_ptr<QTemporaryDir>> temps;
            QString error;
            for (const Target &t : targets) {
                perAccount << gather({qMakePair(t.dir, QStringList{})}, {}, temps, *job, &error);
                job->total += countOf(perAccount.last());
            }
            for (int i = 0; i < targets.size(); ++i) {
                job->setTitle(tr("Restoring mail"), targets.at(i).email);
                *messages += importSources(targets.at(i).store, importedName, perAccount.at(i), *job, &error);
                g_object_unref(targets.at(i).store);
            }
            if (!error.isEmpty()) {
                *notes << error;
            }
        }, [this, targets, job, messages, contacts, events, notes]() {
            for (const Target &t : targets) {
                listFolders(t.accountId);
            }
            const QString done = job->cancelled ? tr("Restore stopped.") : tr("Restored %1 messages into the Imported folder, %2 contacts and %3 events.")
                                                                               .arg(*messages).arg(*contacts).arg(*events);
            finishTransfer(notes->isEmpty(), (QStringList{done} + *notes).join(QLatin1Char(' ')));
        });
    });
}

void MailEngine::runRules(const QString &accountId)
{
    QList<MessageRow> rows;
    for (auto it = m_lastInbox.cbegin(); it != m_lastInbox.cend(); ++it) {
        if (accountId.isEmpty() || it.key() == accountId) {
            rows += it.value();
        }
    }
    const int count = applyRules(rows).size();
    Q_EMIT notice(count == 0 ? tr("No messages in the Inbox matched a rule.")
                  : count == 1 ? tr("Rules took care of 1 message.")
                               : tr("Rules took care of %1 messages.").arg(count));
}

void MailEngine::addMicrosoftCalendar(const QString &id)
{
    const Account *account = m_store.find(id);
    if (!account || account->auth != QLatin1String("microsoft")) {
        return;
    }
    const QString email = account->email;
    m_store.readPassword(id, [email](const QString &refreshToken) {
        if (!refreshToken.isEmpty()) {
            CalendarEngine::instance()->addMicrosoftAccount(email, refreshToken);
        }
    });
}

void MailEngine::signInAgain(const QString &id, const QString &password)
{
    Session::instance().setPassword(id, password);
    m_store.writePassword(id, password);
    setProblem(id, {}, {});
    connectAccount(id);
}

// The time to send goes in the name, so the Outbox needs nothing beside the
// message itself and a restart keeps the schedule.
QString MailEngine::outboxName(const QDateTime &sendAt)
{
    return (sendAt.isValid() ? QStringLiteral("at%1_").arg(sendAt.toSecsSinceEpoch()) : QString()) + QUuid::createUuid().toString(QUuid::Id128);
}

void MailEngine::writeOutbox(const QString &accountId, const QString &name, const QByteArray &message)
{
    QDir().mkpath(outboxDir(accountId));
    QFile file(outboxDir(accountId) + QStringLiteral("/") + name);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(message);
    }
    file.close();
}

void MailEngine::outboxRewritten()
{
    Q_EMIT outboxChanged();
    rebuildFolderModel();
    if (m_folderRole == QLatin1String("outbox")) {
        reloadMessages();
    }
    scheduleOutbox();
}

QString MailEngine::queueOutbox(const QString &accountId, const QByteArray &message, const QDateTime &sendAt)
{
    const QString name = outboxName(sendAt) + QStringLiteral(".eml");
    writeOutbox(accountId, name, message);
    outboxRewritten();
    return name;
}

QStringList MailEngine::queueOutboxCopies(const QString &accountId, const QList<QByteArray> &copies, const QDateTime &sendAt)
{
    if (copies.size() == 1) {
        return {queueOutbox(accountId, copies.first(), sendAt)};
    }
    // How many there are goes in the name too, so one that has gone is missed.
    const QString shared = outboxName(sendAt);
    QStringList names;
    for (const QByteArray &copy : copies) {
        names.append(QStringLiteral("%1-%2of%3.eml").arg(shared).arg(names.size() + 1).arg(copies.size()));
        writeOutbox(accountId, names.last(), copy);
    }
    outboxRewritten();
    return names;
}

QDateTime MailEngine::outboxSendAt(const QString &fileName)
{
    static const QRegularExpression at(QStringLiteral("^at(\\d+)_"));
    const auto m = at.match(fileName);
    return m.hasMatch() ? QDateTime::fromSecsSinceEpoch(m.captured(1).toLongLong()) : QDateTime();
}

bool MailEngine::cancelOutbox(const QString &accountId, const QString &fileName)
{
    QStringList names{fileName};
    static const QRegularExpression copy(QStringLiteral("^(.+)-\\d+of(\\d+)\\.eml$"));
    if (const auto m = copy.match(fileName); m.hasMatch()) {
        names.clear();
        for (int n = 1; n <= m.captured(2).toInt(); ++n) {
            names.append(QStringLiteral("%1-%2of%3.eml").arg(m.captured(1)).arg(n).arg(m.captured(2)));
        }
    }
    // A message on its way has been renamed out of the Outbox's list, so
    // there is nothing to take back. Taking one is a rename too: whoever is
    // first has it.
    const QString dir = outboxDir(accountId) + QStringLiteral("/");
    const QString taken = QStringLiteral(".taken");
    QStringList held;
    for (const QString &name : std::as_const(names)) {
        if (!QFile::rename(dir + name, dir + name + taken)) {
            break;
        }
        held.append(name);
    }
    const bool all = held.size() == names.size();
    for (const QString &name : std::as_const(held)) {
        if (all) {
            QFile::remove(dir + name + taken);
        } else {
            QFile::rename(dir + name + taken, dir + name);
        }
    }
    outboxRewritten();
    return all;
}

void MailEngine::scheduleOutbox()
{
    QDateTime next;
    for (const Account &a : m_store.accounts()) {
        for (const QString &name : QDir(outboxDir(a.id)).entryList({QStringLiteral("at*.eml")}, QDir::Files)) {
            const QDateTime when = outboxSendAt(name);
            if (when.isValid() && (!next.isValid() || when < next)) {
                next = when;
            }
        }
    }
    if (!next.isValid()) {
        m_outboxTimer.stop();
        return;
    }
    const qint64 wait = QDateTime::currentDateTime().msecsTo(next);
    m_outboxTimer.start(int(qBound<qint64>(0, wait, 24LL * 3600 * 1000)));
}

void MailEngine::rememberRecipients(const QStringList &addresses)
{
    QSettings settings;
    QStringList list = settings.value(QStringLiteral("mail/recipients")).toStringList();
    for (const QString &a : addresses) {
        const QString t = a.trimmed();
        if (t.isEmpty()) {
            continue;
        }
        list.removeIf([&t](const QString &e) {
            return e.compare(t, Qt::CaseInsensitive) == 0;
        });
        list.prepend(t);
    }
    while (list.size() > 300) {
        list.removeLast();
    }
    settings.setValue(QStringLiteral("mail/recipients"), list);
}

QStringList MailEngine::fromAddresses(const QString &accountId) const
{
    const Account *a = m_store.find(accountId);
    if (!a) {
        return {};
    }
    QStringList out{a->fullName.isEmpty() ? a->email : QStringLiteral("%1 <%2>").arg(a->fullName, a->email)};
    for (const QString &alias : a->aliases) {
        const QString t = alias.trimmed();
        if (t.isEmpty()) {
            continue;
        }
        out << (t.contains(QLatin1Char('<')) || a->fullName.isEmpty() ? t : QStringLiteral("%1 <%2>").arg(a->fullName, t));
    }
    return out;
}

QVariantList MailEngine::suggestRecipients(const QString &text, int limit)
{
    const QString needle = text.trimmed();
    QVariantList out;
    if (needle.isEmpty()) {
        return out;
    }
    QSet<QString> seen;
    static const QRegularExpression wordBreak(QStringLiteral("[\\s,.]+"));
    const auto matches = [&needle](const QString &name, const QString &address) {
        if (address.startsWith(needle, Qt::CaseInsensitive)) {
            return true;
        }
        for (const QString &word : name.split(wordBreak, Qt::SkipEmptyParts)) {
            if (word.startsWith(needle, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return name.startsWith(needle, Qt::CaseInsensitive);
    };
    const auto add = [&](const QString &name, const QString &address) {
        const QString key = address.toLower();
        if (address.isEmpty() || seen.contains(key) || out.size() >= limit) {
            return;
        }
        seen.insert(key);
        out << QVariantMap{{QStringLiteral("kind"), QStringLiteral("person")},
                           {QStringLiteral("name"), name.isEmpty() ? address : name},
                           {QStringLiteral("address"), address},
                           {QStringLiteral("detail"), address}};
    };

    // People first, as Outlook puts contacts before other addresses.
    if (PeopleEngine *people = PeopleEngine::instance()) {
        for (const QVariant &g : people->groups()) {
            const QVariantMap group = g.toMap();
            const QString name = group.value(QStringLiteral("name")).toString();
            if (out.size() >= limit || !name.contains(needle, Qt::CaseInsensitive)) {
                continue;
            }
            const QStringList members = people->recipients(group.value(QStringLiteral("kind")).toString(), group.value(QStringLiteral("value")).toString());
            if (members.isEmpty()) {
                continue;
            }
            out << QVariantMap{{QStringLiteral("kind"), QStringLiteral("group")},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("address"), QString()},
                               {QStringLiteral("detail"), members.size() == 1 ? tr("1 person") : tr("%1 people").arg(members.size())},
                               {QStringLiteral("members"), members}};
        }
        for (const QVariant &p : people->list(QStringLiteral("all"), {}, needle)) {
            const QVariantMap person = p.toMap();
            if (person.value(QStringLiteral("hasEmail")).toBool()) {
                add(person.value(QStringLiteral("name")).toString(), person.value(QStringLiteral("detail")).toString());
            }
        }
    }

    // Then whoever was written to from here, newest first.
    static const QRegularExpression named(QStringLiteral("^\\s*\"?([^\"<]*?)\"?\\s*<([^>]+)>\\s*$"));
    for (const QString &entry : QSettings().value(QStringLiteral("mail/recipients")).toStringList()) {
        const auto m = named.match(entry);
        const QString name = m.hasMatch() ? m.captured(1) : QString();
        const QString address = m.hasMatch() ? m.captured(2) : entry;
        if (matches(name, address)) {
            add(name, address);
        }
    }

    // Then anyone in the mail already read.
    if (m_correspondentsDirty) {
        m_correspondentsDirty = false;
        m_correspondents.clear();
        QSet<QString> known;
        for (const QList<MessageRow> &rows : std::as_const(m_folderRows)) {
            for (const MessageRow &r : rows) {
                const QString name = r.outgoing ? QString() : r.fromName;
                const QString address = r.outgoing ? r.toAddress : r.fromAddress;
                if (!address.isEmpty() && !known.contains(address.toLower())) {
                    known.insert(address.toLower());
                    m_correspondents.append({name, address});
                }
            }
        }
    }
    for (const auto &[name, address] : std::as_const(m_correspondents)) {
        if (out.size() >= limit) {
            break;
        }
        if (matches(name, address)) {
            add(name, address);
        }
    }
    return out;
}

// Sends what waited in the Outbox, oldest first, once the account is
// reachable again.
void MailEngine::sendOutbox()
{
    if (!m_online) {
        return;
    }
    for (const Account &a : m_store.accounts()) {
        QFileInfoList files;
        const QDateTime now = QDateTime::currentDateTime();
        for (const QFileInfo &file : QDir(outboxDir(a.id)).entryInfoList({QStringLiteral("*.eml")}, QDir::Files, QDir::Time | QDir::Reversed)) {
            const QDateTime when = outboxSendAt(file.fileName());
            if (!when.isValid() || when <= now.addSecs(1)) {
                files << file;
            }
        }
        if (files.isEmpty() || !m_live.value(a.id).smtp || Session::instance().password(a.id).isEmpty()) {
            continue;
        }
        CamelService *smtp = m_live[a.id].smtp;
        g_object_ref(smtp);
        const QString id = a.id;
        // Gmail and Microsoft's servers file what is sent through them in
        // Sent items themselves; a copy from Mail would be a second one.
        const QString smtpHost = a.smtpHost.toLower();
        const bool filesItself = a.provider == QLatin1String("gmail") || a.provider == QLatin1String("outlook") || a.auth == QLatin1String("microsoft")
            || smtpHost.endsWith(QLatin1String(".office365.com")) || smtpHost.endsWith(QLatin1String(".outlook.com"))
            || smtpHost.endsWith(QLatin1String("gmail.com"));
        // A message that keeps failing (a bad address, too big) is passed
        // over after a few tries so the ones behind it still go.
        QFileInfoList due;
        for (const QFileInfo &file : std::as_const(files)) {
            if (m_outboxFailures.value(file.filePath()) < 3) {
                due << file;
            }
        }
        if (due.isEmpty()) {
            continue;
        }
        auto failed = std::make_shared<bool>(false);
        auto failure = std::make_shared<QString>();
        auto failedFiles = std::make_shared<QStringList>();
        auto sentFiles = std::make_shared<QStringList>();
        // What each message sent answers, and when it was written.
        auto answered = std::make_shared<QList<QPair<QList<quint64>, qint64>>>();
        const ConnectionCheck::Server server = outgoingOf(a);
        run([this, smtp, server, files = due, id, filesItself, failed, failure, failedFiles, sentFiles, answered]() {
            for (const QFileInfo &file : files) {
                // Claimed by renaming: Undo send and a second send of the
                // Outbox both leave a claimed message alone.
                const QString claimed = file.filePath() + QStringLiteral(".sending");
                if (!QFile::rename(file.filePath(), claimed)) {
                    continue;
                }
                CamelMimeMessage *message = camel_mime_message_new();
                CamelStream *stream = camel_stream_fs_new_with_name(claimed.toUtf8().constData(), O_RDONLY, 0, nullptr);
                bool sent = false;
                bool reached = true;
                if (stream && camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr)) {
                    CamelAddress *from = CAMEL_ADDRESS(camel_mime_message_get_from(message));
                    CamelAddress *recipients = CAMEL_ADDRESS(camel_internet_address_new());
                    for (const char *type : {CAMEL_RECIPIENT_TYPE_TO, CAMEL_RECIPIENT_TYPE_CC, CAMEL_RECIPIENT_TYPE_BCC}) {
                        if (CamelInternetAddress *list = camel_mime_message_get_recipients(message, type)) {
                            camel_address_cat(recipients, CAMEL_ADDRESS(list));
                        }
                    }
                    // Encrypted mail with someone in Bcc is a file for each,
                    // which says who it goes to (Composer::protect). Bcc
                    // itself is only ever for the copy in Sent items.
                    const QString envelope = str(camel_medium_get_header(CAMEL_MEDIUM(message), "X-Wildos-Envelope")).trimmed();
                    const bool copy = camel_medium_get_header(CAMEL_MEDIUM(message), "X-Wildos-Copy") != nullptr;
                    QByteArray bcc;
                    if (!envelope.isEmpty()) {
                        g_object_unref(recipients);
                        recipients = CAMEL_ADDRESS(camel_internet_address_new());
                        if (envelope != QLatin1String("-")) {
                            camel_address_unformat(recipients, envelope.toUtf8().constData());
                        }
                        bcc = QByteArray(camel_medium_get_header(CAMEL_MEDIUM(message), "Bcc"));
                        for (const char *name : {"X-Wildos-Envelope", "X-Wildos-Copy", "Bcc"}) {
                            camel_medium_remove_header(CAMEL_MEDIUM(message), name);
                        }
                    }
                    gboolean saved = FALSE;
                    GError *error = nullptr;
                    if (envelope == QLatin1String("-")) {
                        sent = true;
                    } else if (camel_service_connect_sync(smtp, nullptr, &error)) {
                        sent = camel_transport_send_to_sync(CAMEL_TRANSPORT(smtp), message, from, recipients, &saved, nullptr, &error);
                    } else {
                        reached = false;
                    }
                    if (!sent) {
                        *failed = true;
                        const bool auth = g_error_matches(error, CAMEL_SERVICE_ERROR, CAMEL_SERVICE_ERROR_CANT_AUTHENTICATE);
                        *failure = reached || auth ? plainError(error, QString()) : serverError(server, error, QString());
                    }
                    g_clear_error(&error);
                    g_object_unref(recipients);
                    if (sent && !camel_medium_get_header(CAMEL_MEDIUM(message), "Auto-Submitted")) {
                        CamelMessageInfo *info = camel_message_info_new_from_message(nullptr, message);
                        QList<quint64> references;
                        if (const GArray *refs = info ? camel_message_info_get_references(info) : nullptr) {
                            for (guint i = 0; i < refs->len; ++i) {
                                references.append(g_array_index(refs, guint64, i));
                            }
                        }
                        answered->append({references, qint64(camel_mime_message_get_date(message, nullptr))});
                        g_clear_object(&info);
                    }
                    if (!bcc.isEmpty()) {
                        camel_medium_set_header(CAMEL_MEDIUM(message), "Bcc", bcc.constData());
                    }
                    if (sent && !filesItself && !saved && !copy) {
                        if (CamelFolder *folder = roleFolderSync(id, QStringLiteral("sent"), nullptr)) {
                            CamelMessageInfo *info = camel_message_info_new(nullptr);
                            camel_message_info_set_flags(info, CAMEL_MESSAGE_SEEN, CAMEL_MESSAGE_SEEN);
                            camel_folder_append_message_sync(folder, message, info, nullptr, nullptr, nullptr);
                            g_object_unref(info);
                        }
                    }
                }
                g_clear_object(&stream);
                g_object_unref(message);
                if (!sent) {
                    QFile::rename(claimed, file.filePath());
                    // The server couldn't be reached: the rest would fail
                    // the same way, so they all wait for the next try. One
                    // the server turned down doesn't hold up the others.
                    if (!reached) {
                        break;
                    }
                    failedFiles->append(file.filePath());
                    continue;
                }
                sentFiles->append(file.filePath());
                QFile::remove(claimed);
            }
            g_object_unref(smtp);
        }, [this, failed, failure, failedFiles, sentFiles, answered]() {
            for (const auto &[references, when] : std::as_const(*answered)) {
                personReplied(references, QDateTime::fromSecsSinceEpoch(when));
            }
            for (const QString &f : std::as_const(*sentFiles)) {
                m_outboxFailures.remove(f);
            }
            bool newlyStuck = false;
            for (const QString &f : std::as_const(*failedFiles)) {
                if (++m_outboxFailures[f] == 3) {
                    newlyStuck = true;
                }
            }
            if (newlyStuck) {
                Q_EMIT notice(tr("A message in the Outbox couldn't be sent after several tries. Open the Outbox to check it. %1").arg(*failure).trimmed());
            } else if (*failed) {
                Q_EMIT notice(tr("Couldn't send yet, so it's waiting in the Outbox. %1").arg(*failure).trimmed());
            }
            Q_EMIT outboxChanged();
            rebuildFolderModel();
            if (m_folderRole == QLatin1String("outbox")) {
                reloadMessages();
            }
            scheduleOutbox();
        });
    }
}

namespace
{
QString junkListsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/junk.json");
}

QString normalisedSender(const QString &entry)
{
    QString e = entry.trimmed().toLower();
    if (e.startsWith(QLatin1Char('<')) && e.endsWith(QLatin1Char('>'))) {
        e = e.mid(1, e.size() - 2);
    }
    return e;
}
}

void MailEngine::loadJunkLists()
{
    QFile file(junkListsPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    m_blocked = json.value(QStringLiteral("blocked")).toVariant().toStringList();
    m_safe = json.value(QStringLiteral("safe")).toVariant().toStringList();
}

void MailEngine::saveJunkLists()
{
    QDir().mkpath(QFileInfo(junkListsPath()).absolutePath());
    QSaveFile file(junkListsPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("blocked"), QJsonArray::fromStringList(m_blocked)},
                                             {QStringLiteral("safe"), QJsonArray::fromStringList(m_safe)}})
                       .toJson());
        file.commit();
    }
    Q_EMIT junkListsChanged();
}

bool MailEngine::listed(const QStringList &list, const QString &address) const
{
    const QString a = normalisedSender(address);
    if (a.isEmpty()) {
        return false;
    }
    for (const QString &entry : list) {
        if (entry.startsWith(QLatin1Char('@')) ? a.endsWith(entry) : a == entry) {
            return true;
        }
    }
    return false;
}

void MailEngine::addBlockedSender(const QString &entry)
{
    const QString e = normalisedSender(entry);
    if (e.isEmpty() || m_blocked.contains(e)) {
        return;
    }
    // One list or the other: blocking someone takes them off the safe list.
    m_safe.removeAll(e);
    m_blocked.append(e);
    saveJunkLists();
}

void MailEngine::addSafeSender(const QString &entry)
{
    const QString e = normalisedSender(entry);
    if (e.isEmpty() || m_safe.contains(e)) {
        return;
    }
    m_blocked.removeAll(e);
    m_safe.append(e);
    saveJunkLists();
}

void MailEngine::removeBlockedSender(const QString &entry)
{
    if (m_blocked.removeAll(entry) > 0) {
        saveJunkLists();
    }
}

void MailEngine::removeSafeSender(const QString &entry)
{
    if (m_safe.removeAll(entry) > 0) {
        saveJunkLists();
    }
}

QString MailEngine::senderOf(const QString &key) const
{
    if (const MessageRow *r = m_messageModel->row(key)) {
        return r->fromAddress;
    }
    return {};
}

QString MailEngine::senderNameOf(const QString &key) const
{
    if (const MessageRow *r = m_messageModel->row(key)) {
        return r->fromName.isEmpty() ? r->fromAddress : r->fromName;
    }
    return {};
}

QVariantMap MailEngine::messageInfo(const QString &key) const
{
    const MessageRow *r = m_messageModel->row(key);
    if (!r) {
        return {};
    }
    return {{QStringLiteral("subject"), r->subject},
            {QStringLiteral("from"), r->fromName.isEmpty() ? r->fromAddress : r->fromName},
            {QStringLiteral("address"), r->fromAddress},
            {QStringLiteral("date"), r->date},
            {QStringLiteral("preview"), r->preview}};
}

void MailEngine::blockSender(const QString &key)
{
    const QString address = senderOf(key);
    if (address.isEmpty()) {
        return;
    }
    addBlockedSender(address);
    if (m_folderRole != QLatin1String("junk")) {
        junkKeys({key});
    }
    Q_EMIT notice(tr("Mail from %1 now goes to Junk email.").arg(address));
}

void MailEngine::neverBlockSender(const QString &key)
{
    const QString address = senderOf(key);
    if (address.isEmpty()) {
        return;
    }
    addSafeSender(address);
    if (m_folderRole == QLatin1String("junk")) {
        notJunk(key);
    }
    Q_EMIT notice(tr("Mail from %1 will never go to Junk email.").arg(address));
}

void MailEngine::applyJunkLists(const QString &role, const QList<MessageRow> &rows)
{
    QStringList keys;
    for (const MessageRow &r : rows) {
        const bool blocked = listed(m_blocked, r.fromAddress) && !listed(m_safe, r.fromAddress);
        if (role == QLatin1String("inbox") ? blocked : listed(m_safe, r.fromAddress)) {
            keys.append(r.key());
        }
    }
    if (keys.isEmpty()) {
        return;
    }
    m_quiet = true;
    if (role == QLatin1String("inbox")) {
        junkKeys(keys);
    } else {
        for (const QString &key : std::as_const(keys)) {
            notJunk(key);
        }
    }
    m_quiet = false;
}

void MailEngine::sweep(const QString &key, int choice, const QString &target)
{
    const MessageRow *picked = m_messageModel->row(key);
    if (!picked) {
        return;
    }
    const QString accountId = picked->accountId;
    const QString folder = picked->folder;
    const QString address = normalisedSender(picked->fromAddress);
    const QList<MessageRow> rows = m_folderRows.value(accountId + keySep + folder);
    QList<MessageRow> theirs;
    for (const MessageRow &r : rows) {
        if (normalisedSender(r.fromAddress) == address) {
            theirs.append(r);
        }
    }
    std::sort(theirs.begin(), theirs.end(), [](const MessageRow &a, const MessageRow &b) {
        return a.date > b.date;
    });
    QStringList now;
    const QDateTime tenDaysAgo = QDateTime::currentDateTime().addDays(-10);
    for (int i = 0; i < theirs.size(); ++i) {
        if ((choice == 2 && i == 0) || (choice == 3 && theirs[i].date >= tenDaysAgo)) {
            continue;
        }
        now.append(theirs[i].key());
    }
    if (!now.isEmpty()) {
        if (target.isEmpty()) {
            removeKeys(now);
        } else {
            moveKeys(now, target);
        }
    }
    if (choice < 1 || choice > 3) {
        return;
    }
    const QVariantMap action = target.isEmpty() ? QVariantMap{{QStringLiteral("type"), QStringLiteral("delete")}}
                                                : QVariantMap{{QStringLiteral("type"), QStringLiteral("move")}, {QStringLiteral("folder"), target}};
    QVariantMap rule{{QStringLiteral("id"), AccountStore::newId()},
                     {QStringLiteral("name"), tr("Sweep: %1").arg(picked->fromName.isEmpty() ? address : picked->fromName)},
                     {QStringLiteral("enabled"), true},
                     {QStringLiteral("accountId"), accountId},
                     {QStringLiteral("match"), QStringLiteral("any")},
                     {QStringLiteral("conditions"), QVariantList{QVariantMap{{QStringLiteral("field"), QStringLiteral("from")}, {QStringLiteral("text"), address}}}},
                     {QStringLiteral("actions"), QVariantList{action}},
                     {QStringLiteral("stop"), true}};
    if (choice == 2) {
        rule.insert(QStringLiteral("sweep"), QStringLiteral("latest"));
    } else if (choice == 3) {
        rule.insert(QStringLiteral("sweep"), QStringLiteral("older"));
        rule.insert(QStringLiteral("days"), 10);
    }
    QVariantList rules = m_rules;
    rules.append(rule);
    setRules(rules);
}

void MailEngine::applySweeps(const QString &accountId, const QList<MessageRow> &inboxRows)
{
    QHash<QString, QStringList> moves;
    for (const QVariant &v : std::as_const(m_rules)) {
        const QVariantMap rule = v.toMap();
        const QString kind = rule.value(QStringLiteral("sweep")).toString();
        if (kind.isEmpty() || !rule.value(QStringLiteral("enabled"), true).toBool()
            || rule.value(QStringLiteral("accountId")).toString() != accountId) {
            continue;
        }
        const QVariantList conditions = rule.value(QStringLiteral("conditions")).toList();
        const QString address = conditions.isEmpty() ? QString() : normalisedSender(conditions.first().toMap().value(QStringLiteral("text")).toString());
        QList<MessageRow> theirs;
        for (const MessageRow &r : inboxRows) {
            if (!address.isEmpty() && normalisedSender(r.fromAddress) == address) {
                theirs.append(r);
            }
        }
        std::sort(theirs.begin(), theirs.end(), [](const MessageRow &a, const MessageRow &b) {
            return a.date > b.date;
        });
        const QDateTime cutoff = QDateTime::currentDateTime().addDays(-rule.value(QStringLiteral("days"), 10).toInt());
        const QVariantList actions = rule.value(QStringLiteral("actions")).toList();
        const QVariantMap action = actions.isEmpty() ? QVariantMap() : actions.first().toMap();
        const QString where = action.value(QStringLiteral("type")).toString() == QLatin1String("move")
            ? action.value(QStringLiteral("folder")).toString()
            : QString();
        for (int i = 0; i < theirs.size(); ++i) {
            if ((kind == QLatin1String("latest") && i == 0) || (kind == QLatin1String("older") && theirs[i].date >= cutoff)) {
                continue;
            }
            moves[where].append(theirs[i].key());
        }
    }
    if (moves.isEmpty()) {
        return;
    }
    m_quiet = true;
    for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
        if (it.key().isEmpty()) {
            removeKeys(it.value());
        } else {
            moveKeys(it.value(), it.key());
        }
    }
    m_quiet = false;
}

void MailEngine::flagFor(const QStringList &keys, const QDateTime &due)
{
    const QByteArray when = due.isValid() ? due.toString(Qt::ISODate).toUtf8() : QByteArray();
    for (const QString &key : keys) {
        QString accountId, full, uid;
        if (!splitKey(key, &accountId, &full, &uid)) {
            continue;
        }
        run([this, accountId, full, uid, when]() {
            if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                    camel_message_info_set_flags(mi, CAMEL_MESSAGE_FLAGGED, CAMEL_MESSAGE_FLAGGED);
                    camel_message_info_set_user_tag(mi, "due-by", when.isEmpty() ? nullptr : when.constData());
                    camel_message_info_set_user_tag(mi, "completed-on", nullptr);
                    g_object_unref(mi);
                }
            }
        }, [this]() {
            reloadMessages();
        });
    }
}

void MailEngine::completeFlag(const QStringList &keys)
{
    const QByteArray now = QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8();
    for (const QString &key : keys) {
        QString accountId, full, uid;
        if (!splitKey(key, &accountId, &full, &uid)) {
            continue;
        }
        run([this, accountId, full, uid, now]() {
            if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                    camel_message_info_set_flags(mi, CAMEL_MESSAGE_FLAGGED, 0);
                    camel_message_info_set_user_tag(mi, "completed-on", now.constData());
                    g_object_unref(mi);
                }
            }
        }, [this]() {
            reloadMessages();
        });
    }
}

void MailEngine::clearFlag(const QStringList &keys)
{
    for (const QString &key : keys) {
        QString accountId, full, uid;
        if (!splitKey(key, &accountId, &full, &uid)) {
            continue;
        }
        run([this, accountId, full, uid]() {
            if (CamelFolder *folder = folderSync(accountId, full, nullptr)) {
                if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, uid.toUtf8().constData())) {
                    camel_message_info_set_flags(mi, CAMEL_MESSAGE_FLAGGED, 0);
                    camel_message_info_set_user_tag(mi, "due-by", nullptr);
                    camel_message_info_set_user_tag(mi, "completed-on", nullptr);
                    g_object_unref(mi);
                }
            }
        }, [this]() {
            reloadMessages();
        });
    }
}

void MailEngine::loadSource(const QString &key)
{
    QString accountId, full, uid;
    if (!splitKey(key, &accountId, &full, &uid)) {
        return;
    }
    auto text = std::make_shared<QString>();
    run([this, accountId, full, uid, text]() {
        GError *error = nullptr;
        CamelFolder *folder = folderSync(accountId, full, &error);
        CamelMimeMessage *message = folder ? camel_folder_get_message_sync(folder, uid.toUtf8().constData(), nullptr, &error) : nullptr;
        if (message) {
            GByteArray *bytes = g_byte_array_new();
            CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
            camel_data_wrapper_write_to_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr);
            *text = QString::fromUtf8(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
            g_object_unref(stream);
            g_object_unref(message);
        } else {
            *text = tr("This message isn't on this PC yet, and the server couldn't be reached.");
        }
        g_clear_error(&error);
    }, [this, key, text]() {
        Q_EMIT sourceReady(key, *text);
    });
}

bool MailEngine::saveText(const QUrl &file, const QString &text) const
{
    QSaveFile out(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    out.write(text.toUtf8());
    return out.commit();
}

bool MailEngine::isFavourite(const QString &accountId, const QString &fullName) const
{
    return QSettings().value(QStringLiteral("mail/favourites")).toStringList().contains(accountId + keySep + fullName);
}

void MailEngine::setFavourite(const QString &accountId, const QString &fullName, bool on)
{
    QSettings settings;
    QStringList list = settings.value(QStringLiteral("mail/favourites")).toStringList();
    const QString item = accountId + keySep + fullName;
    list.removeAll(item);
    if (on) {
        list.append(item);
    }
    settings.setValue(QStringLiteral("mail/favourites"), list);
    rebuildFolderModel();
}
