#include "sendercheck.h"

#include "links.h"
#include "mailengine.h"
#include "peopleengine.h"
#include "searchindex.h"
#include "senderimages.h"

#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QThreadPool>

namespace
{
const QChar keySep = QLatin1Char('\x1f');
// A mailbox with less mail than this has heard from nobody yet, and the
// line would be on everything.
constexpr int enoughMail = 20;

QString domainOf(const QString &address)
{
    return address.section(QLatin1Char('@'), -1).toLower();
}

// Gmail takes dots in a name as nothing and + as a note to self.
QString mailbox(const QString &address)
{
    QString name = address.section(QLatin1Char('@'), 0, -2).toLower().section(QLatin1Char('+'), 0, 0);
    name.remove(QLatin1Char('.'));
    QString domain = domainOf(address);
    if (domain == QLatin1String("googlemail.com")) {
        domain = QStringLiteral("gmail.com");
    }
    return name + QLatin1Char('@') + domain;
}

// Whether two addresses are different people: another site, or another
// mailbox at one that gives them to anybody. shop.co.uk writing as both
// sales@ and no-reply@ is one sender.
bool apart(const QString &a, const QString &b)
{
    const QString first = mailbox(a);
    const QString second = mailbox(b);
    if (siteOf(domainOf(first)) != siteOf(domainOf(second))) {
        return true;
    }
    return SenderImages::freeMail(domainOf(first)) && first != second;
}

QString addressInName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("[\\w.%+-]+@[\\w-]+(?:\\.[\\w-]+)+"), QRegularExpression::UseUnicodePropertiesOption);
    return re.match(name).captured(0);
}

enum class Dmarc { Unsaid, Fine, Failed, FailedUnasked };

// "mx.example; spf=pass ...; dmarc=fail (p=REJECT dis=NONE) header.from=x"
Dmarc dmarcIn(QString value)
{
    // The domain's owner asks for nothing to be done about it: (p=NONE) from
    // most servers, action=none from Microsoft's.
    static const QRegularExpression unasked(QStringLiteral("\\bdmarc\\s*=\\s*fail\\b[^;]*?(?:\\(\\s*p=none\\b|\\baction=none\\b)"), QRegularExpression::CaseInsensitiveOption);
    const bool nothingAsked = unasked.match(value).hasMatch();
    // Comments and quoted words can say anything, the sender's own included.
    static const QRegularExpression quoted(QStringLiteral("\"[^\"]*\""));
    static const QRegularExpression comment(QStringLiteral("\\([^()]*\\)"));
    value.remove(quoted);
    while (value.contains(comment)) {
        value.remove(comment);
    }
    static const QRegularExpression result(QStringLiteral("(?:^|;)\\s*dmarc\\s*=\\s*(\\w+)"), QRegularExpression::CaseInsensitiveOption);
    const auto m = result.match(value);
    if (!m.hasMatch()) {
        return Dmarc::Unsaid;
    }
    if (m.captured(1).compare(QLatin1String("fail"), Qt::CaseInsensitive) != 0) {
        return Dmarc::Fine;
    }
    return nothingAsked ? Dmarc::FailedUnasked : Dmarc::Failed;
}

// Every server a message passes writes its headers above the ones already
// there, so the topmost Authentication-Results is the last server's, the
// person's own provider. Some providers (iCloud) split theirs over several
// in a row: those count too, up to the next Received, below which is what an
// earlier server or the sender wrote. Among them the first to mention DMARC
// has the say. A sender can still get a header read here when the provider
// writes none, but only a failure is ever acted on, so a forged one gains
// them nothing.
Dmarc dmarcOf(const CamelNameValueArray *headers)
{
    bool started = false;
    for (guint i = 0; i < camel_name_value_array_get_length(headers); ++i) {
        const gchar *name = nullptr;
        const gchar *value = nullptr;
        if (!camel_name_value_array_get(headers, i, &name, &value) || !name || !value) {
            continue;
        }
        if (started && g_ascii_strcasecmp(name, "Received") == 0) {
            break;
        }
        if (g_ascii_strcasecmp(name, "Authentication-Results") == 0) {
            started = true;
            const Dmarc said = dmarcIn(QString::fromUtf8(value));
            if (said != Dmarc::Unsaid) {
                return said;
            }
        }
    }
    return Dmarc::Unsaid;
}

QString header(CamelMimeMessage *message, const char *name)
{
    return QString::fromUtf8(camel_medium_get_header(CAMEL_MEDIUM(message), name)).trimmed();
}

bool writtenTo(const QString &address)
{
    for (const QString &entry : QSettings().value(QStringLiteral("mail/recipients")).toStringList()) {
        if (entry.compare(address, Qt::CaseInsensitive) == 0 || entry.contains(QLatin1Char('<') + address + QLatin1Char('>'), Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

// Looking through every folder happens behind everything else, one message
// at a time.
QThreadPool *lookups()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool(QCoreApplication::instance());
        p->setMaxThreadCount(1);
        p->setThreadPriority(QThread::LowPriority);
        return p;
    }();
    return pool;
}

// Senders found to be known, so the next message from them asks nothing.
QSet<QString> &heardFrom()
{
    static QSet<QString> addresses;
    return addresses;
}
}

SenderCheck::Facts SenderCheck::read(CamelMimeMessage *message)
{
    Facts facts;
    CamelInternetAddress *from = camel_mime_message_get_from(message);
    const gchar *name = nullptr;
    const gchar *address = nullptr;
    if (from && camel_internet_address_get(from, 0, &name, &address)) {
        facts.name = QString::fromUtf8(name);
        facts.address = QString::fromUtf8(address).trimmed();
    }
    CamelInternetAddress *replyTo = camel_mime_message_get_reply_to(message);
    if (replyTo && camel_internet_address_get(replyTo, 0, &name, &address)) {
        const QString answers = QString::fromUtf8(address).trimmed();
        if (answers.contains(QLatin1Char('@')) && siteOf(domainOf(answers)) != siteOf(domainOf(facts.address))) {
            facts.replyTo = answers;
        }
    }
    facts.list = !header(message, "List-Id").isEmpty() || !header(message, "List-Post").isEmpty();
    static const QRegularExpression many(QStringLiteral("^(bulk|list|junk)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression machine(QStringLiteral("^auto-"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression noReply(QStringLiteral("^(no|do[-_.]?not)[-_.]?reply"), QRegularExpression::CaseInsensitiveOption);
    facts.bulk = facts.list || !header(message, "List-Unsubscribe").isEmpty() || many.match(header(message, "Precedence")).hasMatch()
        || machine.match(header(message, "Auto-Submitted")).hasMatch() || noReply.match(facts.address).hasMatch();
    const Dmarc dmarc = dmarcOf(camel_medium_get_headers(CAMEL_MEDIUM(message)));
    // Lists break DMARC all day long by passing mail on, and where the
    // domain's owner doesn't mind, neither does this. A header that says
    // "list" is easily forged, so it excuses nothing on its own.
    facts.unproven = dmarc == Dmarc::Failed || (dmarc == Dmarc::FailedUnasked && !facts.list);
    return facts;
}

QString SenderCheck::warning(const Facts &facts)
{
    if (facts.address.isEmpty()) {
        return {};
    }
    QStringList said;
    const QString named = addressInName(facts.name);
    // Google Groups and the like write "'ann@shop.example' via Team".
    const bool passedOn = facts.list && facts.name.contains(QLatin1String(" via "));
    if (!named.isEmpty() && !passedOn && apart(named, facts.address)) {
        said << tr("The name shows %1, but this message came from %2.").arg(named, facts.address);
    }
    if (facts.unproven) {
        said << tr("Your email provider couldn't confirm this message is really from %1. It may be a scam, or it may have been passed on by a mailing list or another address.")
                    .arg(domainOf(facts.address));
    }
    if (!said.isEmpty() && !facts.replyTo.isEmpty()) {
        said << tr("Replies would go to %1.").arg(facts.replyTo);
    }
    return said.join(QLatin1Char(' '));
}

QString SenderCheck::note(const Facts &facts)
{
    QString line = tr("You don't often get email from %1.").arg(facts.address);
    // Shops and contact forms take answers elsewhere all the time. Someone
    // with a free address of their own has no such reason to.
    if (!facts.replyTo.isEmpty() && SenderImages::freeMail(domainOf(facts.address))) {
        line += QLatin1Char(' ') + tr("Replies would go to %1.").arg(facts.replyTo);
    }
    return line;
}

bool SenderCheck::isContact(const QString &address)
{
    PeopleEngine *people = PeopleEngine::instance();
    // Until the address books are read, nobody is called a stranger.
    return !people->ready() || !people->list(QStringLiteral("all"), {}, address).isEmpty();
}

std::shared_ptr<std::atomic_bool> SenderCheck::ifStranger(MailEngine *engine, const QString &key, const Facts &facts, std::function<void()> stranger)
{
    const QString address = facts.address.toLower();
    QString accountId, folderName, uid;
    if (!engine || facts.bulk || !address.contains(QLatin1Char('@')) || heardFrom().contains(address) || !MailEngine::splitKey(key, &accountId, &folderName, &uid)
        || folderName == QLatin1String(".outbox") || engine->isDraft(key) || engine->inBinOrJunk(key) || writtenTo(address)) {
        return {};
    }
    // The person's own addresses, and anyone at the same workplace.
    for (const QVariant &a : engine->accountList()) {
        const QString id = a.toMap().value(QStringLiteral("id")).toString();
        for (const QString &own : engine->fromAddresses(id)) {
            const QString plain = own.contains(QLatin1Char('<')) ? own.section(QLatin1Char('<'), 1).section(QLatin1Char('>'), 0, 0) : own;
            if (!apart(plain.trimmed(), address)) {
                return {};
            }
        }
    }
    QStringList folders{accountId + keySep + folderName};
    for (const QVariant &f : engine->searchFolderChoices()) {
        const QString folder = f.toMap().value(QStringLiteral("key")).toString();
        if (!folders.contains(folder)) {
            folders << folder;
        }
    }
    auto stop = std::make_shared<std::atomic_bool>(false);
    lookups()->start([engine, address, accountId, folderName, uid, folders, stop, stranger]() {
        const QByteArray self = uid.toUtf8();
        quint64 messageId = 0;
        if (CamelFolder *folder = *stop ? nullptr : engine->folderSync(accountId, folderName, nullptr)) {
            if (CamelMessageInfo *info = camel_folder_get_message_info(folder, self.constData())) {
                messageId = camel_message_info_get_message_id(info);
                g_object_unref(info);
            }
        }
        // Nothing in Sent more likely means it hasn't been fetched yet than
        // that the person has never written to anyone.
        CamelFolder *sent = engine->roleFolderSync(accountId, QStringLiteral("sent"), nullptr);
        if (!sent || camel_folder_get_message_count(sent) <= 0) {
            return;
        }
        bool known = SearchIndex::instance().hasOtherFrom(address, messageId);
        // The index only holds mail whose text is on this PC. Camel's
        // summaries have the sender and recipients of all of it.
        QByteArray quoted = address.toUtf8();
        quoted.replace("\\", "\\\\").replace("\"", "\\\"");
        const QByteArray expr = "(match-all (or (header-contains \"from\" \"" + quoted + "\") (header-contains \"to\" \"" + quoted + "\") (header-contains \"cc\" \"" + quoted + "\")))";
        int mail = 0;
        for (const QString &name : folders) {
            if (*stop) {
                return;
            }
            if (known) {
                break;
            }
            CamelFolder *folder = engine->folderSync(name.section(keySep, 0, 0), name.section(keySep, 1, 1), nullptr);
            if (!folder) {
                continue;
            }
            mail += qMax(0, camel_folder_get_message_count(folder));
            GPtrArray *uids = camel_folder_search_by_expression(folder, expr.constData(), nullptr, nullptr);
            if (!uids) {
                continue;
            }
            for (guint i = 0; i < uids->len && !known; ++i) {
                const char *found = static_cast<const char *>(uids->pdata[i]);
                if (name == folders.first() && self == found) {
                    continue;
                }
                if (CamelMessageInfo *info = camel_folder_get_message_info(folder, found)) {
                    // Gmail files one message under several labels.
                    known = messageId == 0 || camel_message_info_get_message_id(info) != messageId;
                    g_object_unref(info);
                }
            }
            camel_folder_search_free(folder, uids);
        }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [address, known, mail, stop, stranger]() {
            if (known) {
                heardFrom().insert(address);
            } else if (mail >= enoughMail && !*stop) {
                stranger();
            }
        }, Qt::QueuedConnection);
    });
    return stop;
}
