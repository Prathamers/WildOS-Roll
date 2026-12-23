#include "dataservice.h"

#include "calendarengine.h"
#include "camelsession.h"
#include "composer.h"
#include "mailengine.h"
#include "messageview.h"
#include "peopleengine.h"
#include "tasksengine.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <memory>

// Methods, each taking and giving JSON:
//
//   mail.accounts                       the accounts, which is the default
//   mail.folders     {account?}         folders with their role and counts
//   mail.list        {account?, folder?, role?="inbox", unread?, flagged?,
//                     since?, limit?=25, refresh?}
//   mail.search      {text, account?, limit?=25, server?=true, bin?}
//   mail.read        {key, max?=20000}  the whole message as text
//   mail.save_attachments {key, folder?=Downloads}
//   mail.act         {keys, action: read|unread|flag|unflag|archive|delete|
//                     junk|notjunk|move, folder?}
//   mail.send        {to, cc?, bcc?, subject?, text, account?, reply?,
//                     replyAll?, forward?, attachments?, at?}
//   calendar.calendars
//   calendar.events  {from?=today, days?=7, text?}
//   calendar.event   {key}
//   calendar.save    {title, start, end, allDay?, location?, description?,
//                     calendarUid?, attendees?, reminder?, repeat?, key?}
//   calendar.remove  {key, wholeSeries?}
//   calendar.respond {key, status: accepted|tentative|declined}
//   people.list      {text?, group?, favourites?, limit?=50}
//   people.get       {key}
//   people.save      {the contact as people.get gives it}
//   tasks.lists
//   tasks.list       {list?="all", text?, done?, limit?=100}
//   tasks.add        {title, list?, due?, dueAllDay?, important?, myDay?, notes?}
//   tasks.update     {key, title?, notes?, due?, dueAllDay?, done?, important?, myDay?}
//   tasks.remove     {key}
//
// A message key is account, folder and uid joined by U+001F, as Mail's own.

namespace
{
const QString busName = QStringLiteral("org.wildos.Mail.Data");
const QString objectPath = QStringLiteral("/Data");
const QChar keySep = QLatin1Char('\x1f');

// The mail answers are lists a person reads through; more than this is
// never useful in one go.
constexpr int maxRows = 200;

QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QJsonValue json(const QVariant &v)
{
    return QJsonValue::fromVariant(v);
}

QString iso(const QDateTime &t)
{
    return t.isValid() ? t.toOffsetFromUtc(t.offsetFromUtc()).toString(Qt::ISODate) : QString();
}

struct Row {
    QString key, account, folder, fromName, fromAddress, to, subject, preview;
    QDateTime date;
    bool unread = false, flagged = false, attachment = false;
};

void parseAddress(const gchar *raw, QString *name, QString *address)
{
    CamelInternetAddress *addr = camel_internet_address_new();
    if (raw && camel_address_decode(CAMEL_ADDRESS(addr), raw) > 0) {
        const char *n = nullptr;
        const char *a = nullptr;
        camel_internet_address_get(addr, 0, &n, &a);
        *name = str(n);
        *address = str(a);
    }
    g_object_unref(addr);
}

Row rowOf(const QString &account, const QString &folder, CamelMessageInfo *mi)
{
    Row r;
    r.account = account;
    r.folder = folder;
    r.key = account + keySep + folder + keySep + str(camel_message_info_get_uid(mi));
    parseAddress(camel_message_info_get_from(mi), &r.fromName, &r.fromAddress);
    r.to = str(camel_message_info_get_to(mi));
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
    return r;
}

QJsonObject rowJson(const Row &r)
{
    QJsonObject o{{QStringLiteral("key"), r.key},
                  {QStringLiteral("account"), r.account},
                  {QStringLiteral("folder"), r.folder},
                  {QStringLiteral("from"), r.fromName.isEmpty() ? r.fromAddress : r.fromName},
                  {QStringLiteral("fromAddress"), r.fromAddress},
                  {QStringLiteral("to"), r.to},
                  {QStringLiteral("subject"), r.subject},
                  {QStringLiteral("date"), iso(r.date)},
                  {QStringLiteral("unread"), r.unread}};
    if (!r.preview.isEmpty()) {
        o.insert(QStringLiteral("preview"), r.preview.left(240));
    }
    if (r.flagged) {
        o.insert(QStringLiteral("flagged"), true);
    }
    if (r.attachment) {
        o.insert(QStringLiteral("attachment"), true);
    }
    return o;
}

QByteArray quoted(const QString &text)
{
    QByteArray escaped = text.toUtf8();
    escaped.replace("\\", "\\\\").replace("\"", "\\\"");
    return "\"" + escaped + "\"";
}

// Matches every message, deleted ones aside, that meets the asks.
QByteArray expression(const QJsonObject &args, const QByteArray &also = {})
{
    QByteArrayList parts{"(not (system-flag \"Deleted\"))"};
    if (args.value(QStringLiteral("unread")).toBool()) {
        parts << "(not (system-flag \"Seen\"))";
    }
    if (args.value(QStringLiteral("flagged")).toBool()) {
        parts << "(system-flag \"Flagged\")";
    }
    const QDateTime since = QDateTime::fromString(args.value(QStringLiteral("since")).toString(), Qt::ISODate);
    if (since.isValid()) {
        parts << "(> (get-received-date) " + QByteArray::number(since.toSecsSinceEpoch()) + ")";
    }
    if (!also.isEmpty()) {
        parts << also;
    }
    return "(match-all (and " + parts.join(' ') + "))";
}

int limitOf(const QJsonObject &args, int otherwise, int most)
{
    const int n = args.value(QStringLiteral("limit")).toInt(otherwise);
    return qBound(1, n, most);
}

QStringList strings(const QJsonValue &v)
{
    if (v.isString()) {
        return v.toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
    }
    QStringList out;
    for (const QJsonValue &item : v.toArray()) {
        out << item.toString();
    }
    for (QString &s : out) {
        s = s.trimmed();
    }
    out.removeAll(QString());
    return out;
}

QString htmlOf(const QString &text)
{
    QString html;
    for (const QString &para : text.split(QStringLiteral("\n\n"))) {
        html += QStringLiteral("<p>") + para.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</p>");
    }
    return html;
}

QString textOfHtml(QString html)
{
    static const QRegularExpression hidden(QStringLiteral("<(style|script|head)[^>]*>.*?</\\1>"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression breaks(QStringLiteral("<(br|/p|/div|/tr|/h[1-6]|/li)[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression blankLines(QStringLiteral("\\n\\s*\\n\\s*(\\n\\s*)+"));
    html.remove(hidden);
    html.replace(breaks, QStringLiteral("\n"));
    html.replace(tags, QString());
    html.replace(QLatin1String("&nbsp;"), QLatin1String(" ")).replace(QLatin1String("&amp;"), QLatin1String("&"));
    html.replace(QLatin1String("&lt;"), QLatin1String("<")).replace(QLatin1String("&gt;"), QLatin1String(">"));
    html.replace(QLatin1String("&quot;"), QLatin1String("\"")).replace(QLatin1String("&#39;"), QLatin1String("'"));
    html.replace(blankLines, QStringLiteral("\n\n"));
    return html.trimmed();
}

// Gmail keeps each message in All Mail as well as its labels; one row each.
void dedupe(QList<Row> &rows)
{
    QSet<QString> seen;
    QList<Row> out;
    for (const Row &r : std::as_const(rows)) {
        const QString id = r.account + r.fromAddress + r.subject + QString::number(r.date.toSecsSinceEpoch());
        if (!seen.contains(id)) {
            seen.insert(id);
            out << r;
        }
    }
    rows = out;
}

void newestFirst(QList<Row> &rows)
{
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        return a.date > b.date;
    });
}

QJsonArray rowsJson(const QList<Row> &rows, int limit)
{
    QJsonArray out;
    for (int i = 0; i < rows.size() && i < limit; ++i) {
        out << rowJson(rows.at(i));
    }
    return out;
}

// An engine that has only just started is connected before its lists have
// arrived: its first answer waits until changes stop coming for a moment,
// or eight seconds at most.
template<typename Engine, typename Signal>
void settle(QObject *context, Engine *engine, Signal changed, bool *warm, const std::function<void()> &then)
{
    if (*warm) {
        then();
        return;
    }
    auto quiet = std::make_shared<QTimer>();
    auto limit = std::make_shared<QTimer>();
    auto once = std::make_shared<bool>(false);
    auto conn = std::make_shared<QMetaObject::Connection>();
    auto finish = [quiet, limit, once, conn, warm, then]() {
        if (std::exchange(*once, true)) {
            return;
        }
        QObject::disconnect(*conn);
        quiet->stop();
        limit->stop();
        *warm = true;
        then();
    };
    quiet->setSingleShot(true);
    limit->setSingleShot(true);
    *conn = QObject::connect(engine, changed, context, [quiet]() {
        quiet->start(600);
    });
    QObject::connect(quiet.get(), &QTimer::timeout, context, finish);
    QObject::connect(limit.get(), &QTimer::timeout, context, finish);
    quiet->start(2500);
    limit->start(8000);
}
}

DataService::DataService(QObject *parent)
    : QObject(parent)
{
}

bool DataService::publish(bool takeOver)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.registerObject(objectPath, this, QDBusConnection::ExportScriptableSlots)) {
        return false;
    }
    const auto reply = bus.interface()->registerService(busName,
                                                        takeOver ? QDBusConnectionInterface::ReplaceExistingService : QDBusConnectionInterface::DontQueueService,
                                                        QDBusConnectionInterface::AllowReplacement);
    return reply.isValid() && reply.value() == QDBusConnectionInterface::ServiceRegistered;
}

QString DataService::Call(const QString &method, const QString &json)
{
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.isEmpty() ? QByteArrayLiteral("{}") : json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        sendErrorReply(QStringLiteral("org.wildos.Mail.Data.BadArguments"), QStringLiteral("The arguments must be a JSON object."));
        return {};
    }
    setDelayedReply(true);
    const QDBusMessage call = message();
    auto answered = std::make_shared<bool>(false);
    const Done done = [call, answered](const QJsonValue &result) {
        if (std::exchange(*answered, true)) {
            return;
        }
        const QJsonObject out{{QStringLiteral("result"), result}};
        QDBusConnection::sessionBus().send(call.createReply(QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact))));
    };
    const Fail fail = [call, answered](const QString &why) {
        if (std::exchange(*answered, true)) {
            return;
        }
        QDBusConnection::sessionBus().send(call.createErrorReply(QStringLiteral("org.wildos.Mail.Data.Failed"), why));
    };
    dispatch(method, doc.object(), done, fail);
    return {};
}

void DataService::dispatch(const QString &method, const QJsonObject &args, const Done &done, const Fail &fail)
{
    if (method == QLatin1String("mail.accounts")) {
        mailAccounts(done);
    } else if (method == QLatin1String("mail.folders")) {
        mailFolders(args, done);
    } else if (method == QLatin1String("mail.list")) {
        mailList(args, done, fail);
    } else if (method == QLatin1String("mail.search")) {
        mailSearch(args, done, fail);
    } else if (method == QLatin1String("mail.read")) {
        mailRead(args, done, fail);
    } else if (method == QLatin1String("mail.save_attachments")) {
        mailSaveAttachments(args, done, fail);
    } else if (method == QLatin1String("mail.act")) {
        mailAct(args, done, fail);
    } else if (method == QLatin1String("mail.send")) {
        mailSend(args, done, fail);
    } else if (method == QLatin1String("calendar.calendars")) {
        calendarList(done, fail);
    } else if (method == QLatin1String("calendar.events")) {
        calendarEvents(args, done, fail);
    } else if (method == QLatin1String("calendar.event")) {
        calendarEvent(args, done, fail);
    } else if (method == QLatin1String("calendar.save")) {
        calendarSave(args, done, fail);
    } else if (method == QLatin1String("calendar.remove")) {
        calendarRemove(args, done, fail);
    } else if (method == QLatin1String("calendar.respond")) {
        calendarRespond(args, done, fail);
    } else if (method == QLatin1String("people.list")) {
        peopleList(args, done, fail);
    } else if (method == QLatin1String("people.get")) {
        peopleGet(args, done, fail);
    } else if (method == QLatin1String("people.save")) {
        peopleSave(args, done, fail);
    } else if (method == QLatin1String("tasks.lists")) {
        tasksLists(done, fail);
    } else if (method == QLatin1String("tasks.list")) {
        tasksList(args, done, fail);
    } else if (method == QLatin1String("tasks.add")) {
        tasksAdd(args, done, fail);
    } else if (method == QLatin1String("tasks.update")) {
        tasksUpdate(args, done, fail);
    } else if (method == QLatin1String("tasks.remove")) {
        tasksRemove(args, done, fail);
    } else {
        fail(QStringLiteral("There is no method called %1.").arg(method));
    }
}

void DataService::whenReady(const std::function<bool()> &ready, int waitMs, const std::function<void()> &then)
{
    if (ready()) {
        then();
        return;
    }
    auto *timer = new QTimer(this);
    auto waited = std::make_shared<int>(0);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [timer, waited, waitMs, ready, then]() {
        *waited += 100;
        if (ready() || *waited >= waitMs) {
            timer->stop();
            timer->deleteLater();
            then();
        }
    });
    timer->start();
}

void DataService::mailAccounts(const Done &done)
{
    MailEngine *engine = MailEngine::instance();
    QJsonArray out;
    for (const QVariant &v : engine->accountList()) {
        const QVariantMap a = v.toMap();
        QJsonObject o{{QStringLiteral("id"), a.value(QStringLiteral("id")).toString()},
                      {QStringLiteral("email"), a.value(QStringLiteral("email")).toString()},
                      {QStringLiteral("name"), a.value(QStringLiteral("name")).toString()},
                      {QStringLiteral("fullName"), a.value(QStringLiteral("fullName")).toString()},
                      {QStringLiteral("connected"), a.value(QStringLiteral("connected")).toBool()},
                      {QStringLiteral("default"), a.value(QStringLiteral("isDefault")).toBool()}};
        const QString problem = a.value(QStringLiteral("problem")).toString();
        if (!problem.isEmpty()) {
            o.insert(QStringLiteral("problem"), problem);
        }
        out << o;
    }
    done(out);
}

void DataService::mailFolders(const QJsonObject &args, const Done &done)
{
    MailEngine *engine = MailEngine::instance();
    const QString only = args.value(QStringLiteral("account")).toString();
    QJsonArray out;
    QMutexLocker lock(&engine->m_folderLock);
    for (const Account &a : engine->m_store.accounts()) {
        if (!only.isEmpty() && a.id != only) {
            continue;
        }
        for (const FolderEntry &f : engine->m_live.value(a.id).folders) {
            out << QJsonObject{{QStringLiteral("account"), a.id},
                               {QStringLiteral("folder"), f.fullName},
                               {QStringLiteral("name"), f.displayName},
                               {QStringLiteral("role"), f.role},
                               {QStringLiteral("unread"), f.unread},
                               {QStringLiteral("total"), f.total}};
        }
    }
    done(out);
}

void DataService::mailList(const QJsonObject &args, const Done &done, const Fail &fail)
{
    MailEngine *engine = MailEngine::instance();
    const QString only = args.value(QStringLiteral("account")).toString();
    const QString folderName = args.value(QStringLiteral("folder")).toString();
    const QString role = args.value(QStringLiteral("role")).toString(QStringLiteral("inbox"));
    QList<QPair<QString, QString>> folders;
    QSet<QString> online;
    {
        QMutexLocker lock(&engine->m_folderLock);
        for (const Account &a : engine->m_store.accounts()) {
            if (!only.isEmpty() && a.id != only) {
                continue;
            }
            const QString full = folderName.isEmpty() ? engine->roleFullName(a.id, role) : folderName;
            if (!full.isEmpty()) {
                folders.append({a.id, full});
            }
            if (engine->m_online && engine->m_live.value(a.id).connected) {
                online.insert(a.id);
            }
        }
    }
    if (folders.isEmpty()) {
        fail(only.isEmpty() ? QStringLiteral("No account has a folder like that.") : QStringLiteral("That account has no folder like that."));
        return;
    }
    const QByteArray expr = expression(args);
    const int limit = limitOf(args, 25, maxRows);
    const bool refresh = args.value(QStringLiteral("refresh")).toBool();
    auto rows = std::make_shared<QList<Row>>();
    QPointer<DataService> self(this);
    QThreadPool::globalInstance()->start([self, engine, folders, online, expr, limit, refresh, rows, done]() {
        for (const auto &[account, full] : folders) {
            CamelFolder *folder = engine->folderSync(account, full, nullptr);
            if (!folder) {
                continue;
            }
            if (refresh && online.contains(account)) {
                camel_folder_refresh_info_sync(folder, nullptr, nullptr);
            }
            camel_folder_summary_prepare_fetch_all(camel_folder_get_folder_summary(folder), nullptr);
            if (GPtrArray *uids = camel_folder_search_by_expression(folder, expr.constData(), nullptr, nullptr)) {
                for (guint i = 0; i < uids->len; ++i) {
                    if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                        rows->append(rowOf(account, full, mi));
                        g_object_unref(mi);
                    }
                }
                camel_folder_search_free(folder, uids);
            }
        }
        newestFirst(*rows);
        dedupe(*rows);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, rows, limit, done]() {
            if (self) {
                done(QJsonObject{{QStringLiteral("total"), int(rows->size())}, {QStringLiteral("messages"), rowsJson(*rows, limit)}});
            }
        }, Qt::QueuedConnection);
    });
}

void DataService::mailSearch(const QJsonObject &args, const Done &done, const Fail &fail)
{
    const QString text = args.value(QStringLiteral("text")).toString().trimmed();
    if (text.isEmpty()) {
        fail(QStringLiteral("Say what to search for."));
        return;
    }
    MailEngine *engine = MailEngine::instance();
    const QString only = args.value(QStringLiteral("account")).toString();
    const bool bins = args.value(QStringLiteral("bin")).toBool();
    const bool server = args.value(QStringLiteral("server")).toBool(true);
    QList<QPair<QString, QString>> local;
    QList<QPair<QString, QString>> remote;
    {
        QMutexLocker lock(&engine->m_folderLock);
        for (const Account &a : engine->m_store.accounts()) {
            if (!only.isEmpty() && a.id != only) {
                continue;
            }
            const MailEngine::Live live = engine->m_live.value(a.id);
            QString allMail;
            for (const FolderEntry &f : live.folders) {
                if (!bins && (f.role == QLatin1String("trash") || f.role == QLatin1String("junk"))) {
                    continue;
                }
                local.append({a.id, f.fullName});
                if (f.role == QLatin1String("all")) {
                    allMail = f.fullName;
                }
            }
            if (server && engine->m_online && live.connected) {
                // One search of All Mail finds what a search of every label would.
                if (!allMail.isEmpty()) {
                    remote.append({a.id, allMail});
                } else {
                    for (const FolderEntry &f : live.folders) {
                        if (bins || (f.role != QLatin1String("trash") && f.role != QLatin1String("junk"))) {
                            remote.append({a.id, f.fullName});
                        }
                    }
                }
            }
        }
    }
    const QByteArray headerExpr = expression(args, "(or (header-contains \"subject\" " + quoted(text) + ") (header-contains \"from\" " + quoted(text)
                                                    + ") (header-contains \"to\" " + quoted(text) + ") (header-contains \"cc\" " + quoted(text) + "))");
    const QByteArray bodyExpr = expression(args, "(body-contains " + quoted(text) + ")");
    const int limit = limitOf(args, 25, maxRows);
    auto rows = std::make_shared<QList<Row>>();
    QPointer<DataService> self(this);
    QThreadPool::globalInstance()->start([self, engine, local, remote, headerExpr, bodyExpr, text, limit, rows, done]() {
        const auto collect = [&](CamelFolder *folder, const QString &account, const QString &full, const QByteArray &expr) {
            if (GPtrArray *uids = camel_folder_search_by_expression(folder, expr.constData(), nullptr, nullptr)) {
                for (guint i = 0; i < uids->len; ++i) {
                    if (CamelMessageInfo *mi = camel_folder_get_message_info(folder, static_cast<const char *>(uids->pdata[i]))) {
                        rows->append(rowOf(account, full, mi));
                        g_object_unref(mi);
                    }
                }
                camel_folder_search_free(folder, uids);
            }
        };
        for (const auto &[account, full] : local) {
            if (CamelFolder *folder = engine->folderSync(account, full, nullptr)) {
                camel_folder_summary_prepare_fetch_all(camel_folder_get_folder_summary(folder), nullptr);
                collect(folder, account, full, headerExpr);
            }
        }
        // The words inside messages: Camel asks the server for mail not kept here.
        for (const auto &[account, full] : remote) {
            if (CamelFolder *folder = engine->folderSync(account, full, nullptr)) {
                collect(folder, account, full, bodyExpr);
            }
        }
        newestFirst(*rows);
        dedupe(*rows);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, rows, limit, done]() {
            if (self) {
                done(QJsonObject{{QStringLiteral("total"), int(rows->size())}, {QStringLiteral("messages"), rowsJson(*rows, limit)}});
            }
        }, Qt::QueuedConnection);
    });
}

namespace
{
// Loads a message the way the reading pane does (fetching it if it isn't
// kept here) without marking it read, then runs then() with it.
void withMessage(QObject *owner, const QString &key, const std::function<void(MessageView *)> &then, const std::function<void(const QString &)> &fail)
{
    QString account, folder, uid;
    if (!MailEngine::splitKey(key, &account, &folder, &uid)) {
        fail(QStringLiteral("That isn't a message key."));
        return;
    }
    auto *view = new MessageView(owner);
    // Other programs get no decrypted mail, and nobody a passphrase prompt
    // they didn't ask for.
    view->setUnattended();
    auto finished = std::make_shared<bool>(false);
    QObject::connect(view, &MessageView::loaded, owner, [view, finished, then, fail]() {
        if (view->loading() || std::exchange(*finished, true)) {
            return;
        }
        if (!view->error().isEmpty()) {
            fail(view->error());
        } else {
            then(view);
        }
        view->deleteLater();
    });
    QTimer::singleShot(60000, view, [view, finished, fail]() {
        if (!std::exchange(*finished, true)) {
            fail(QStringLiteral("The message took too long to arrive."));
            view->deleteLater();
        }
    });
    view->setKey(key);
}
}

void DataService::mailRead(const QJsonObject &args, const Done &done, const Fail &fail)
{
    const QString key = args.value(QStringLiteral("key")).toString();
    const int most = qBound(500, args.value(QStringLiteral("max")).toInt(20000), 200000);
    withMessage(this, key, [key, most, done](MessageView *view) {
        QString text = view->plainText().trimmed();
        if (text.isEmpty()) {
            text = textOfHtml(view->html());
        }
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        QJsonObject out{{QStringLiteral("key"), key},
                        {QStringLiteral("subject"), view->subject()},
                        {QStringLiteral("from"), view->fromName()},
                        {QStringLiteral("fromAddress"), view->fromAddress()},
                        {QStringLiteral("to"), view->to()},
                        {QStringLiteral("cc"), view->cc()},
                        {QStringLiteral("date"), view->date()},
                        {QStringLiteral("account"), view->accountName()},
                        {QStringLiteral("text"), text.left(most)}};
        if (view->isEncrypted()) {
            out.insert(QStringLiteral("encrypted"), true);
        }
        if (text.size() > most) {
            out.insert(QStringLiteral("cutShort"), true);
        }
        QJsonArray files;
        for (const QVariant &a : view->attachments()) {
            const QVariantMap m = a.toMap();
            files << QJsonObject{{QStringLiteral("name"), m.value(QStringLiteral("name")).toString()},
                                 {QStringLiteral("size"), m.value(QStringLiteral("size")).toString()},
                                 {QStringLiteral("type"), m.value(QStringLiteral("type")).toString()}};
        }
        if (!files.isEmpty()) {
            out.insert(QStringLiteral("attachments"), files);
        }
        if (!view->calendarData().isEmpty()) {
            out.insert(QStringLiteral("invitation"), true);
        }
        done(out);
    }, fail);
}

void DataService::mailSaveAttachments(const QJsonObject &args, const Done &done, const Fail &fail)
{
    const QString key = args.value(QStringLiteral("key")).toString();
    QString dir = args.value(QStringLiteral("folder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    }
    if (!QDir().mkpath(dir)) {
        fail(QStringLiteral("Couldn't make the folder %1.").arg(dir));
        return;
    }
    withMessage(this, key, [dir, done, fail](MessageView *view) {
        QJsonArray saved;
        for (int i = 0; i < view->m_attachmentData.size(); ++i) {
            const QString path = view->writeAttachment(i, dir);
            if (!path.isEmpty()) {
                saved << path;
            }
        }
        if (saved.isEmpty()) {
            fail(QStringLiteral("That message has no attachments to save."));
            return;
        }
        done(saved);
    }, fail);
}

void DataService::mailAct(const QJsonObject &args, const Done &done, const Fail &fail)
{
    const QStringList keys = strings(args.value(QStringLiteral("keys")));
    const QString action = args.value(QStringLiteral("action")).toString();
    if (keys.isEmpty()) {
        fail(QStringLiteral("Say which messages."));
        return;
    }
    MailEngine *engine = MailEngine::instance();
    if (action == QLatin1String("read") || action == QLatin1String("unread")) {
        engine->setReadKeys(keys, action == QLatin1String("read"));
    } else if (action == QLatin1String("flag") || action == QLatin1String("unflag")) {
        engine->setFlaggedKeys(keys, action == QLatin1String("flag"));
    } else if (action == QLatin1String("archive")) {
        engine->transfer(keys, QStringLiteral("archive"), {}, false);
    } else if (action == QLatin1String("delete")) {
        engine->transfer(keys, QStringLiteral("trash"), {}, false);
    } else if (action == QLatin1String("junk")) {
        engine->transfer(keys, QStringLiteral("junk"), {}, true);
    } else if (action == QLatin1String("notjunk")) {
        for (const QString &key : keys) {
            engine->notJunk(key);
        }
    } else if (action == QLatin1String("move")) {
        const QString folder = args.value(QStringLiteral("folder")).toString();
        if (folder.isEmpty()) {
            fail(QStringLiteral("Say which folder to move them to."));
            return;
        }
        engine->transfer(keys, {}, folder, false);
    } else {
        fail(QStringLiteral("Mail can't %1 a message.").arg(action));
        return;
    }
    done(QJsonObject{{QStringLiteral("done"), int(keys.size())}});
}

void DataService::mailSend(const QJsonObject &args, const Done &done, const Fail &fail)
{
    const auto compose = [this, args, done, fail](QVariantMap data) {
        MailEngine *engine = MailEngine::instance();
        const QString account = args.value(QStringLiteral("account")).toString();
        if (!account.isEmpty()) {
            data.insert(QStringLiteral("accountId"), account);
        } else if (!data.contains(QStringLiteral("accountId"))) {
            data.insert(QStringLiteral("accountId"), engine->defaultAccount());
        }
        for (const char *field : {"to", "cc"}) {
            const QStringList given = strings(args.value(QLatin1String(field)));
            if (!given.isEmpty()) {
                data.insert(QLatin1String(field), given);
            }
        }
        const QString subject = args.value(QStringLiteral("subject")).toString();
        if (!subject.isEmpty()) {
            data.insert(QStringLiteral("subject"), subject);
        }
        auto *composer = new Composer(this);
        auto problem = std::make_shared<QString>();
        connect(composer, &Composer::problem, composer, [problem](const QString &text) {
            *problem = text;
        });
        composer->start(data);
        // As the account is set to send: signed or encrypted, or not at all.
        composer->setUnattended();
        const QStringList bcc = strings(args.value(QStringLiteral("bcc")));
        if (!bcc.isEmpty()) {
            composer->setProperty("bcc", bcc.join(QStringLiteral(", ")));
        }
        // The words go above the signature start() put in.
        const QString text = args.value(QStringLiteral("text")).toString();
        const QString html = args.value(QStringLiteral("html")).toString();
        composer->setProperty("bodyHtml", (html.isEmpty() ? htmlOf(text) : html) + composer->property("bodyHtml").toString());
        composer->setProperty("bodyText", (text.isEmpty() ? textOfHtml(html) : text) + composer->property("bodyText").toString());
        for (const QString &path : strings(args.value(QStringLiteral("attachments")))) {
            if (!QFileInfo(path).isFile()) {
                composer->deleteLater();
                fail(QStringLiteral("There's no file at %1.").arg(path));
                return;
            }
            composer->addAttachment(QUrl::fromLocalFile(path));
        }
        const QDateTime at = QDateTime::fromString(args.value(QStringLiteral("at")).toString(), Qt::ISODate);
        const QJsonObject sent{{QStringLiteral("to"), composer->property("to").toString()},
                               {QStringLiteral("subject"), composer->property("subject").toString()},
                               {QStringLiteral("account"), composer->property("accountId").toString()},
                               {QStringLiteral("at"), at.isValid() ? iso(at) : QStringLiteral("now")}};
        composer->sendProtected(at, [composer, problem, sent, done, fail](bool queued) {
            // Long enough for the outbox to take it; the composer isn't needed after.
            QTimer::singleShot(30000, composer, &QObject::deleteLater);
            if (!queued) {
                fail(problem->isEmpty() ? QStringLiteral("Mail couldn't send it.") : *problem);
                return;
            }
            done(sent);
        });
    };

    const QString reply = args.value(QStringLiteral("reply")).toString();
    const QString forward = args.value(QStringLiteral("forward")).toString();
    if (reply.isEmpty() && forward.isEmpty()) {
        if (strings(args.value(QStringLiteral("to"))).isEmpty() && strings(args.value(QStringLiteral("cc"))).isEmpty()
            && strings(args.value(QStringLiteral("bcc"))).isEmpty()) {
            fail(QStringLiteral("Say who it's to."));
            return;
        }
        compose({});
        return;
    }
    const QString mode = !forward.isEmpty() ? QStringLiteral("forward") : args.value(QStringLiteral("replyAll")).toBool() ? QStringLiteral("replyAll") : QStringLiteral("reply");
    withMessage(this, forward.isEmpty() ? reply : forward, [compose, mode](MessageView *view) {
        compose(view->replyData(mode));
    }, fail);
}

CalendarEngine *DataService::calendar()
{
    if (!m_calendar) {
        m_calendar = new CalendarEngine(this);
    }
    return m_calendar;
}

void DataService::loadRange(const QDate &from, const QDate &to, const std::function<void()> &then)
{
    CalendarEngine *engine = calendar();
    whenReady([engine]() { return engine->ready(); }, 15000, [this, engine, from, to, then]() {
        if (engine->rangeStart() == from && engine->rangeEnd() == to) {
            then();
            return;
        }
        // Each calendar answers on its own; the events are in once they stop
        // changing for a moment, or after ten seconds at most.
        auto settle = std::make_shared<QTimer>();
        auto limit = std::make_shared<QTimer>();
        auto once = std::make_shared<bool>(false);
        auto finish = [settle, limit, once, then]() {
            if (std::exchange(*once, true)) {
                return;
            }
            settle->stop();
            limit->stop();
            then();
        };
        settle->setSingleShot(true);
        settle->setInterval(400);
        limit->setSingleShot(true);
        limit->setInterval(10000);
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(engine, &CalendarEngine::eventsChanged, this, [settle]() {
            settle->start();
        });
        connect(settle.get(), &QTimer::timeout, this, [conn, finish]() {
            QObject::disconnect(*conn);
            finish();
        });
        connect(limit.get(), &QTimer::timeout, this, [conn, finish]() {
            QObject::disconnect(*conn);
            finish();
        });
        limit->start();
        settle->start(1500);
        engine->setRange(from, to);
    });
}

void DataService::calendarList(const Done &done, const Fail &fail)
{
    CalendarEngine *engine = calendar();
    whenReady([engine]() { return engine->ready(); }, 15000, [engine, done, fail]() {
        if (!engine->ready()) {
            fail(engine->problem().isEmpty() ? QStringLiteral("The calendars aren't ready yet.") : engine->problem());
            return;
        }
        done(QJsonArray::fromVariantList(engine->calendars()));
    });
}

void DataService::calendarEvents(const QJsonObject &args, const Done &done, const Fail &fail)
{
    QDate from = QDate::fromString(args.value(QStringLiteral("from")).toString().left(10), Qt::ISODate);
    if (!from.isValid()) {
        from = QDate::currentDate();
    }
    const int days = qBound(1, args.value(QStringLiteral("days")).toInt(7), 366);
    const QString text = args.value(QStringLiteral("text")).toString().trimmed();
    CalendarEngine *engine = calendar();
    loadRange(from, from.addDays(days), [engine, from, days, text, done, fail]() {
        if (!engine->ready()) {
            fail(engine->problem().isEmpty() ? QStringLiteral("The calendars aren't ready yet.") : engine->problem());
            return;
        }
        QJsonArray out;
        QSet<QString> seen;
        for (const QVariant &dayValue : engine->agenda(from, days)) {
            for (const QVariant &e : dayValue.toMap().value(QStringLiteral("events")).toList()) {
                QVariantMap m = e.toMap();
                const QString key = m.value(QStringLiteral("key")).toString();
                // An event over several days is listed on its first.
                if (seen.contains(key)) {
                    continue;
                }
                seen.insert(key);
                if (!text.isEmpty() && !m.value(QStringLiteral("title")).toString().contains(text, Qt::CaseInsensitive)
                    && !m.value(QStringLiteral("location")).toString().contains(text, Qt::CaseInsensitive)) {
                    continue;
                }
                for (const char *drop : {"color", "categoryColor", "timeText", "rangeText"}) {
                    m.remove(QLatin1String(drop));
                }
                out << QJsonObject::fromVariantMap(m);
            }
        }
        done(out);
    });
}

void DataService::calendarEvent(const QJsonObject &args, const Done &done, const Fail &fail)
{
    CalendarEngine *engine = calendar();
    const QString key = args.value(QStringLiteral("key")).toString();
    whenReady([engine]() { return engine->ready(); }, 15000, [engine, key, done, fail]() {
        const QVariantMap event = engine->event(key);
        if (event.isEmpty()) {
            fail(QStringLiteral("There's no event with that key."));
            return;
        }
        done(QJsonObject::fromVariantMap(event));
    });
}

void DataService::calendarSave(const QJsonObject &args, const Done &done, const Fail &fail)
{
    CalendarEngine *engine = calendar();
    whenReady([engine]() { return engine->ready(); }, 15000, [this, engine, args, done, fail]() {
        if (!engine->ready()) {
            fail(QStringLiteral("The calendars aren't ready yet."));
            return;
        }
        QVariantMap data = args.toVariantMap();
        const QDateTime start = QDateTime::fromString(data.value(QStringLiteral("start")).toString(), Qt::ISODate);
        if (!start.isValid()) {
            fail(QStringLiteral("Say when it starts, as an ISO date and time."));
            return;
        }
        data.insert(QStringLiteral("start"), start);
        const QDateTime end = QDateTime::fromString(data.value(QStringLiteral("end")).toString(), Qt::ISODate);
        if (end.isValid()) {
            data.insert(QStringLiteral("end"), end);
        } else {
            data.remove(QStringLiteral("end"));
        }
        if (!data.contains(QStringLiteral("end"))) {
            data.insert(QStringLiteral("end"), data.value(QStringLiteral("allDay")).toBool() ? start.addDays(1) : start.addSecs(3600));
        }
        if (data.value(QStringLiteral("calendarUid")).toString().isEmpty()) {
            data.insert(QStringLiteral("calendarUid"), engine->defaultCalendar());
        }
        if (data.value(QStringLiteral("title")).toString().trimmed().isEmpty()) {
            fail(QStringLiteral("Give the event a title."));
            return;
        }
        auto answered = std::make_shared<bool>(false);
        auto conn = std::make_shared<QMetaObject::Connection>();
        auto connFail = std::make_shared<QMetaObject::Connection>();
        *conn = connect(engine, &CalendarEngine::eventsChanged, this, [conn, connFail, answered, data, done]() {
            QObject::disconnect(*conn);
            QObject::disconnect(*connFail);
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("saved"), data.value(QStringLiteral("title")).toString()},
                                 {QStringLiteral("start"), iso(data.value(QStringLiteral("start")).toDateTime())}});
            }
        });
        *connFail = connect(engine, &CalendarEngine::notice, this, [conn, connFail, answered, fail](const QString &text) {
            QObject::disconnect(*conn);
            QObject::disconnect(*connFail);
            if (!std::exchange(*answered, true)) {
                fail(text);
            }
        });
        QTimer::singleShot(15000, this, [conn, connFail, answered, data, done]() {
            QObject::disconnect(*conn);
            QObject::disconnect(*connFail);
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("saved"), data.value(QStringLiteral("title")).toString()},
                                 {QStringLiteral("note"), QStringLiteral("sent to the calendar; it hasn't confirmed yet")}});
            }
        });
        engine->saveEvent(data);
    });
}

void DataService::calendarRemove(const QJsonObject &args, const Done &done, const Fail &fail)
{
    CalendarEngine *engine = calendar();
    const QString key = args.value(QStringLiteral("key")).toString();
    const bool whole = args.value(QStringLiteral("wholeSeries")).toBool();
    whenReady([engine]() { return engine->ready(); }, 15000, [engine, key, whole, done, fail]() {
        if (engine->event(key).isEmpty()) {
            fail(QStringLiteral("There's no event with that key."));
            return;
        }
        engine->removeEvent(key, whole);
        done(QJsonObject{{QStringLiteral("removed"), key}});
    });
}

void DataService::calendarRespond(const QJsonObject &args, const Done &done, const Fail &fail)
{
    CalendarEngine *engine = calendar();
    const QString key = args.value(QStringLiteral("key")).toString();
    const QString status = args.value(QStringLiteral("status")).toString();
    if (status != QLatin1String("accepted") && status != QLatin1String("tentative") && status != QLatin1String("declined")) {
        fail(QStringLiteral("The answer is accepted, tentative or declined."));
        return;
    }
    whenReady([engine]() { return engine->ready(); }, 15000, [engine, key, status, done, fail]() {
        if (engine->event(key).isEmpty()) {
            fail(QStringLiteral("There's no event with that key."));
            return;
        }
        engine->respond(key, status);
        done(QJsonObject{{QStringLiteral("answered"), status}});
    });
}

void DataService::peopleReady(const std::function<void()> &then)
{
    PeopleEngine *engine = PeopleEngine::instance();
    whenReady([engine]() { return engine->ready(); }, 15000, [this, engine, then]() {
        settle(this, engine, &PeopleEngine::contactsChanged, &m_peopleWarm, then);
    });
}

void DataService::tasksReady(const std::function<void()> &then)
{
    TasksEngine *engine = TasksEngine::instance();
    whenReady([engine]() { return engine->ready(); }, 15000, [this, engine, then]() {
        settle(this, engine, &TasksEngine::tasksChanged, &m_tasksWarm, then);
    });
}

void DataService::peopleList(const QJsonObject &args, const Done &done, const Fail &fail)
{
    PeopleEngine *engine = PeopleEngine::instance();
    const QString text = args.value(QStringLiteral("text")).toString();
    const QString group = args.value(QStringLiteral("group")).toString();
    const bool favourites = args.value(QStringLiteral("favourites")).toBool();
    const int limit = limitOf(args, 50, 500);
    peopleReady([engine, text, group, favourites, limit, done, fail]() {
        if (!engine->ready()) {
            fail(engine->problem().isEmpty() ? QStringLiteral("Contacts aren't ready yet.") : engine->problem());
            return;
        }
        const QString kind = !group.isEmpty() ? QStringLiteral("group") : favourites ? QStringLiteral("favourites") : QStringLiteral("all");
        const QVariantList found = engine->list(kind, group, text);
        QJsonArray out;
        for (int i = 0; i < found.size() && i < limit; ++i) {
            QVariantMap m = found.at(i).toMap();
            for (const char *drop : {"photo", "initials", "color", "section"}) {
                m.remove(QLatin1String(drop));
            }
            out << QJsonObject::fromVariantMap(m);
        }
        done(QJsonObject{{QStringLiteral("total"), int(found.size())}, {QStringLiteral("people"), out}});
    });
}

void DataService::peopleGet(const QJsonObject &args, const Done &done, const Fail &fail)
{
    PeopleEngine *engine = PeopleEngine::instance();
    const QString key = args.value(QStringLiteral("key")).toString();
    peopleReady([engine, key, done, fail]() {
        QVariantMap contact = engine->contact(key);
        if (contact.isEmpty()) {
            fail(QStringLiteral("There's no contact with that key."));
            return;
        }
        contact.remove(QStringLiteral("photo"));
        done(QJsonObject::fromVariantMap(contact));
    });
}

void DataService::peopleSave(const QJsonObject &args, const Done &done, const Fail &fail)
{
    PeopleEngine *engine = PeopleEngine::instance();
    peopleReady([this, engine, args, done, fail]() {
        if (!engine->ready()) {
            fail(QStringLiteral("Contacts aren't ready yet."));
            return;
        }
        QVariantMap data = args.toVariantMap();
        if (data.value(QStringLiteral("bookUid")).toString().isEmpty()) {
            data.insert(QStringLiteral("bookUid"), engine->defaultBook());
        }
        auto answered = std::make_shared<bool>(false);
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(engine, &PeopleEngine::saved, this, [conn, answered, done](const QString &key) {
            QObject::disconnect(*conn);
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("saved"), key}});
            }
        });
        QTimer::singleShot(15000, this, [conn, answered, done]() {
            QObject::disconnect(*conn);
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("note"), QStringLiteral("sent to the address book; it hasn't confirmed yet")}});
            }
        });
        engine->saveContact(data);
    });
}

void DataService::tasksLists(const Done &done, const Fail &fail)
{
    TasksEngine *engine = TasksEngine::instance();
    tasksReady([engine, done, fail]() {
        if (!engine->ready()) {
            fail(engine->problem().isEmpty() ? QStringLiteral("Tasks aren't ready yet.") : engine->problem());
            return;
        }
        done(QJsonObject{{QStringLiteral("default"), engine->defaultList()}, {QStringLiteral("lists"), QJsonArray::fromVariantList(engine->lists())}});
    });
}

void DataService::tasksList(const QJsonObject &args, const Done &done, const Fail &fail)
{
    TasksEngine *engine = TasksEngine::instance();
    const QString view = args.value(QStringLiteral("list")).toString(QStringLiteral("all"));
    const QString text = args.value(QStringLiteral("text")).toString();
    const bool finished = args.value(QStringLiteral("done")).toBool();
    const int limit = limitOf(args, 100, 1000);
    tasksReady([engine, view, text, finished, limit, done, fail]() {
        if (!engine->ready()) {
            fail(engine->problem().isEmpty() ? QStringLiteral("Tasks aren't ready yet.") : engine->problem());
            return;
        }
        const QVariantList found = engine->tasks(view, text, finished, QStringLiteral("due"));
        QJsonArray out;
        for (int i = 0; i < found.size() && i < limit; ++i) {
            out << QJsonObject::fromVariantMap(found.at(i).toMap());
        }
        done(QJsonObject{{QStringLiteral("total"), int(found.size())}, {QStringLiteral("tasks"), out}});
    });
}

void DataService::tasksAdd(const QJsonObject &args, const Done &done, const Fail &fail)
{
    TasksEngine *engine = TasksEngine::instance();
    const QString title = args.value(QStringLiteral("title")).toString().trimmed();
    if (title.isEmpty()) {
        fail(QStringLiteral("Give the task a title."));
        return;
    }
    tasksReady([this, engine, args, title, done, fail]() {
        if (!engine->ready()) {
            fail(QStringLiteral("Tasks aren't ready yet."));
            return;
        }
        QString view = args.value(QStringLiteral("list")).toString();
        if (view.isEmpty()) {
            view = engine->defaultList();
        }
        QVariantMap extra;
        const QDateTime due = QDateTime::fromString(args.value(QStringLiteral("due")).toString(), Qt::ISODate);
        if (due.isValid()) {
            extra.insert(QStringLiteral("due"), due);
            extra.insert(QStringLiteral("dueAllDay"), args.value(QStringLiteral("dueAllDay")).toBool(args.value(QStringLiteral("due")).toString().size() <= 10));
        }
        extra.insert(QStringLiteral("important"), args.value(QStringLiteral("important")).toBool());
        extra.insert(QStringLiteral("myDay"), args.value(QStringLiteral("myDay")).toBool());
        const QString notes = args.value(QStringLiteral("notes")).toString();
        auto answered = std::make_shared<bool>(false);
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(engine, &TasksEngine::added, this, [engine, conn, answered, notes, title, done](const QString &key) {
            QObject::disconnect(*conn);
            if (!notes.isEmpty()) {
                engine->setNotes(key, notes);
            }
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("key"), key}, {QStringLiteral("title"), title}});
            }
        });
        QTimer::singleShot(15000, this, [conn, answered, title, done]() {
            QObject::disconnect(*conn);
            if (!std::exchange(*answered, true)) {
                done(QJsonObject{{QStringLiteral("title"), title}, {QStringLiteral("note"), QStringLiteral("sent to the task list; it hasn't confirmed yet")}});
            }
        });
        engine->addTask(title, view, extra);
    });
}

void DataService::tasksUpdate(const QJsonObject &args, const Done &done, const Fail &fail)
{
    TasksEngine *engine = TasksEngine::instance();
    const QString key = args.value(QStringLiteral("key")).toString();
    tasksReady([engine, key, args, done, fail]() {
        if (engine->task(key).isEmpty()) {
            fail(QStringLiteral("There's no task with that key."));
            return;
        }
        if (args.contains(QStringLiteral("title"))) {
            engine->setTitle(key, args.value(QStringLiteral("title")).toString());
        }
        if (args.contains(QStringLiteral("notes"))) {
            engine->setNotes(key, args.value(QStringLiteral("notes")).toString());
        }
        if (args.contains(QStringLiteral("due"))) {
            const QString text = args.value(QStringLiteral("due")).toString();
            engine->setDue(key, QDateTime::fromString(text, Qt::ISODate), args.value(QStringLiteral("dueAllDay")).toBool(text.size() <= 10));
        }
        if (args.contains(QStringLiteral("important"))) {
            engine->setImportant(key, args.value(QStringLiteral("important")).toBool());
        }
        if (args.contains(QStringLiteral("myDay"))) {
            engine->setMyDay(key, args.value(QStringLiteral("myDay")).toBool());
        }
        if (args.contains(QStringLiteral("done"))) {
            engine->setDone(key, args.value(QStringLiteral("done")).toBool());
        }
        done(QJsonObject::fromVariantMap(engine->task(key)));
    });
}

void DataService::tasksRemove(const QJsonObject &args, const Done &done, const Fail &fail)
{
    TasksEngine *engine = TasksEngine::instance();
    const QString key = args.value(QStringLiteral("key")).toString();
    tasksReady([engine, key, done, fail]() {
        if (engine->task(key).isEmpty()) {
            fail(QStringLiteral("There's no task with that key."));
            return;
        }
        engine->remove(key);
        done(QJsonObject{{QStringLiteral("removed"), key}});
    });
}
