#include "composer.h"
#include "attachmentpreview.h"
#include "crypt.h"

#include "quoted.h"
#include "formats.h"

#include <QTextDocumentFragment>
#include <QBuffer>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QImageReader>
#include <QImageWriter>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTime>
#include <QUrl>
#include <QUuid>

#include <functional>
#include <utility>

#include <camel/camel.h>

#include "mailengine.h"

namespace
{
QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

CamelMimePart *textPart(const QString &text, const char *subtype)
{
    CamelMimePart *part = camel_mime_part_new();
    const QByteArray bytes = text.toUtf8();
    const QByteArray type = QByteArray("text/") + subtype + "; charset=utf-8";
    camel_mime_part_set_content(part, bytes.constData(), bytes.size(), type.constData());
    camel_mime_part_set_encoding(part, CAMEL_TRANSFER_ENCODING_QUOTEDPRINTABLE);
    return part;
}

CamelInternetAddress *addresses(const QString &text)
{
    CamelInternetAddress *list = camel_internet_address_new();
    if (!text.trimmed().isEmpty()) {
        camel_address_unformat(CAMEL_ADDRESS(list), text.toUtf8().constData());
    }
    return list;
}

bool validAddresses(const QString &text, QString *bad)
{
    static const QRegularExpression email(QStringLiteral(R"(^[^@\s<>]+@[^@\s<>]+\.[^@\s<>]+$)"));
    CamelInternetAddress *list = addresses(text);
    bool ok = true;
    for (int i = 0; i < camel_address_length(CAMEL_ADDRESS(list)); ++i) {
        const gchar *a = nullptr;
        camel_internet_address_get(list, i, nullptr, &a);
        if (!email.match(str(a)).hasMatch()) {
            *bad = str(a);
            ok = false;
            break;
        }
    }
    g_object_unref(list);
    return ok;
}

// Photos lose everything but the picture: where they were taken, the camera
// and when. The picture is drawn the right way up first, since the rotation
// lives in the same data.
QByteArray cleanPhoto(const QByteArray &data, const QByteArray &format, const QByteArray &readFormat = {})
{
    QBuffer in;
    in.setData(data);
    in.open(QIODevice::ReadOnly);
    QImageReader reader(&in, readFormat.isEmpty() ? format : readFormat);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        return {};
    }
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(92);
    return writer.write(image) ? out : QByteArray();
}

QString quoteHtml(const QString &header, const QString &quote)
{
    if (quote.isEmpty()) {
        return {};
    }
    QString body = quote.toHtmlEscaped();
    body.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    QString head = header.toHtmlEscaped();
    head.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    return QStringLiteral("<br><div>%1</div><blockquote style=\"margin:0 0 0 4px;padding-left:12px;border-left:2px solid #c3c8d4;color:#5c5e62\">%2</blockquote>")
        .arg(head, body);
}

QString quotePlain(const QString &header, const QString &quote)
{
    if (quote.isEmpty()) {
        return {};
    }
    QString out = QStringLiteral("\n\n") + header + QLatin1Char('\n');
    // A draft carried on has its header among the words already.
    for (const QString &line : quote.split(QLatin1Char('\n'))) {
        out += QStringLiteral("> ") + line + QLatin1Char('\n');
    }
    return out;
}

// The worker every composer reads files and builds messages on. One thread,
// so jobs finish in the order they were asked for: a draft never overwrites
// a newer one, and a message sent straight after adding a file carries it.
QThreadPool *composePool()
{
    static QThreadPool *pool = []() {
        auto *p = new QThreadPool(QCoreApplication::instance());
        p->setMaxThreadCount(1);
        return p;
    }();
    return pool;
}

void onGuiThread(std::function<void()> work)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), std::move(work), Qt::QueuedConnection);
}

// Every composer and every draft not yet on the server, so quitting files
// them all first.
QSet<Composer *> &liveComposers()
{
    static QSet<Composer *> set;
    return set;
}

QList<std::weak_ptr<void>> &openDrafts()
{
    static QList<std::weak_ptr<void>> list;
    return list;
}

// Replies set aside by park(), by the key of the message each answers.
QHash<QString, QPointer<Composer>> &parkedReplies()
{
    static QHash<QString, QPointer<Composer>> hash;
    return hash;
}

int &sendsInFlight()
{
    static int n = 0;
    return n;
}

QStringList bareAddresses(const QString &text)
{
    QStringList out;
    CamelInternetAddress *list = addresses(text);
    for (int i = 0; i < camel_address_length(CAMEL_ADDRESS(list)); ++i) {
        const gchar *a = nullptr;
        if (camel_internet_address_get(list, i, nullptr, &a) && a && *a) {
            out.append(str(a).trimmed().toLower());
        }
    }
    g_object_unref(list);
    out.removeDuplicates();
    return out;
}

// How often a draft being written goes to the server. Each copy is a whole
// message uploaded and the old one expunged, so not every pause in typing.
constexpr int uploadEveryMs = 30000;
}

struct Composer::SendTicket {
    QString accountId;
    // The message, then the copies for people in Bcc when it is encrypted.
    QStringList fileNames;
    bool queued = false;
    bool cancelled = false;
};

ParkedReplies *ParkedReplies::instance()
{
    static ParkedReplies *replies = new ParkedReplies(QCoreApplication::instance());
    return replies;
}

ParkedReplies *ParkedReplies::create(QQmlEngine *, QJSEngine *)
{
    ParkedReplies *replies = instance();
    QJSEngine::setObjectOwnership(replies, QJSEngine::CppOwnership);
    return replies;
}

QStringList ParkedReplies::keys() const
{
    QStringList out;
    for (auto it = parkedReplies().cbegin(); it != parkedReplies().cend(); ++it) {
        if (it.value() && it.value()->m_started) {
            out.append(it.key());
        }
    }
    return out;
}

Composer::Composer(QObject *parent)
    : QObject(parent)
{
    m_draftTimer.setSingleShot(true);
    m_draftTimer.setInterval(2000);
    connect(&m_draftTimer, &QTimer::timeout, this, &Composer::saveDraft);
    newDraft();
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, QCoreApplication::instance(), &Composer::flushAll);
    }
    liveComposers().insert(this);
}

Composer::~Composer()
{
    liveComposers().remove(this);
}

void Composer::newDraft()
{
    m_draft = std::make_shared<Draft>();
    m_draft->owner = this;
    m_draft->localName = QUuid::createUuid().toString(QUuid::Id128);
    track(m_draft);
}

void Composer::track(const std::shared_ptr<Draft> &draft)
{
    auto &list = openDrafts();
    list.removeIf([](const std::weak_ptr<void> &w) {
        return w.expired();
    });
    list.append(std::static_pointer_cast<void>(draft));
}

QVariantList Composer::attachments() const
{
    QVariantList list;
    for (int i = 0; i < m_attachments.size(); ++i) {
        const Attachment &a = *m_attachments[i];
        if (!a.ready || a.failed) {
            continue;
        }
        list.append(QVariantMap{{QStringLiteral("name"), a.name},
                                {QStringLiteral("size"), RegionLocale::numeric().formattedDataSize(a.data.size(), 0, QLocale::DataSizeTraditionalFormat)},
                                {QStringLiteral("type"), a.mimeType},
                                {QStringLiteral("thumbnail"), a.thumbnail},
                                {QStringLiteral("photo"), a.photoCleaned},
                                {QStringLiteral("uncleaned"), a.photoUncleaned},
                                {QStringLiteral("index"), i}});
    }
    return list;
}

void Composer::start(const QVariantMap &data)
{
    stopProtecting();
    m_draftTimer.stop();
    m_accountId = data.value(QStringLiteral("accountId")).toString();
    if (m_accountId.isEmpty()) {
        m_accountId = MailEngine::instance()->defaultAccount();
    }
    m_fromAddress = data.value(QStringLiteral("from")).toString();
    m_replyTo.clear();
    m_importance.clear();
    m_readReceipt = false;
    m_deliveryReceipt = false;
    m_to = data.value(QStringLiteral("to")).toStringList().join(QStringLiteral(", "));
    m_cc = data.value(QStringLiteral("cc")).toStringList().join(QStringLiteral(", "));
    m_bcc.clear();
    m_subject = data.value(QStringLiteral("subject")).toString();
    m_quoteHeader = data.value(QStringLiteral("quoteHeader")).toString();
    m_quote = data.value(QStringLiteral("quote")).toString();
    m_originalHtml = data.value(QStringLiteral("original")).toString();
    m_inReplyTo = data.value(QStringLiteral("inReplyTo")).toString();
    m_references = data.value(QStringLiteral("references")).toString();
    m_calendarReply = data.value(QStringLiteral("calendarReply")).toString();
    // An answer to an encrypted message is encrypted too.
    m_quotesEncrypted = data.value(QStringLiteral("encrypted")).toBool();
    m_sign = startsWith(m_accountId, QStringLiteral("sign"));
    m_encrypt = data.value(QStringLiteral("encrypted")).toBool() || startsWith(m_accountId, QStringLiteral("encrypt"));
    m_protected.reset();
    m_missingKeys.clear();
    m_uncheckedKeys.clear();
    m_needsKey = false;
    ++m_keyCheck;
    m_saidUnsaved = false;
    m_bodyHtml.clear();
    m_bodyText.clear();
    m_attachments.clear();
    m_savedAt.clear();
    m_dirty = false;
    // The message before this one keeps its own draft, still being filed.
    if (m_draft->owner == this) {
        m_draft->owner.clear();
    }
    newDraft();
    m_started = true;
    // What a draft or the message being forwarded carries.
    for (const QVariant &v : data.value(QStringLiteral("files")).toList()) {
        const QVariantMap f = v.toMap();
        auto a = std::make_shared<Attachment>();
        a->name = f.value(QStringLiteral("name")).toString();
        a->mimeType = f.value(QStringLiteral("mimeType")).toString();
        a->data = f.value(QStringLiteral("data")).toByteArray();
        a->ready = true;
        m_attachments.append(a);
        makeThumbnail(a);
    }
    if (data.value(QStringLiteral("draft")).toBool()) {
        // A draft carried on: its own words, signature and quote already in
        // them, and saving or sending replaces it in Drafts.
        m_bcc = data.value(QStringLiteral("bcc")).toString();
        m_replyTo = data.value(QStringLiteral("replyTo")).toString();
        const QString importance = data.value(QStringLiteral("importance")).toString();
        m_importance = importance == QLatin1String("high") || importance == QLatin1String("low") ? importance : QString();
        m_bodyHtml = data.value(QStringLiteral("body")).toString();
        m_bodyText = data.value(QStringLiteral("plain")).toString();
        if (const qsizetype at = Quoted::startIn(m_bodyHtml); at >= 0) {
            m_originalHtml = m_bodyHtml.mid(at);
            m_originalHtml.remove(QRegularExpression(QStringLiteral(R"(</(?:body|html)\s*>)"), QRegularExpression::CaseInsensitiveOption));
            m_bodyHtml.truncate(at);
            m_bodyText = QTextDocumentFragment::fromHtml(m_bodyHtml).toPlainText();
            m_quote = QTextDocumentFragment::fromHtml(m_originalHtml).toPlainText().trimmed();
        }
        // An encrypted draft says inside how it was to be sent, where nobody
        // else can switch it off. One that doesn't say stays encrypted.
        if (const QString state = data.value(QStringLiteral("draftState")).toString(); !state.isEmpty()) {
            m_sign = state.contains(QLatin1String("sign=1"));
            m_encrypt = !state.contains(QLatin1String("encrypt=0"));
            m_quotesEncrypted = m_quotesEncrypted && !state.contains(QLatin1String("quotes=0"));
        }
        m_draft->uid = data.value(QStringLiteral("draftUid")).toString();
        m_draft->uidAccount = m_accountId;
        // Opened from Drafts while also set aside: this copy carries on, so
        // the two never file over each other.
        for (auto it = parkedReplies().begin(); it != parkedReplies().end();) {
            if (!it.value() || (!m_draft->uid.isEmpty() && it.value()->m_draft->uid == m_draft->uid)) {
                if (it.value()) {
                    it.value()->deleteLater();
                }
                it = parkedReplies().erase(it);
                Q_EMIT ParkedReplies::instance()->changed();
            } else {
                ++it;
            }
        }
        Q_EMIT changed();
        Q_EMIT attachmentsChanged();
        Q_EMIT savedAtChanged();
        Q_EMIT protectionChanged();
        Q_EMIT keysChanged();
        return;
    }
    // The account's signature for a new message, or for a reply or forward.
    const bool reply = !m_inReplyTo.isEmpty() || !m_quote.isEmpty();
    const QString signature = MailEngine::instance()->signatureFor(m_accountId, reply);
    if (!signature.trimmed().isEmpty()) {
        m_bodyHtml = QStringLiteral("<p></p><p></p>") + signature;
        m_bodyText = QStringLiteral("\n\n") + QTextDocumentFragment::fromHtml(signature).toPlainText();
    }
    Q_EMIT protectionChanged();
    Q_EMIT keysChanged();
    Q_EMIT changed();
    Q_EMIT attachmentsChanged();
    Q_EMIT savedAtChanged();
}

void Composer::addAttachment(const QUrl &url)
{
    const QString path = url.toLocalFile();
    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable()) {
        Q_EMIT problem(tr("That file couldn't be opened."));
        return;
    }
    if (info.size() > 25 * 1024 * 1024) {
        Q_EMIT problem(tr("That file is over 25 MB, more than most email providers accept."));
        return;
    }
    // A 25 MB file and a photo re-encoded take a moment: read on the worker,
    // and the tile appears when it is in.
    auto slot = std::make_shared<Attachment>();
    m_attachments.append(slot);
    std::shared_ptr<Draft> draft = m_draft;
    composePool()->start([slot, path, draft]() {
        read(*slot, path);
        onGuiThread([slot, draft]() {
            slot->ready = true;
            Composer *owner = draft->owner;
            if (!owner || !owner->m_attachments.contains(slot)) {
                return;
            }
            if (slot->failed) {
                owner->m_attachments.removeOne(slot);
                Q_EMIT owner->problem(tr("That file couldn't be opened."));
                return;
            }
            Q_EMIT owner->attachmentsChanged();
            owner->touch();
        });
    });
}

void Composer::read(Attachment &a, const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        a.failed = true;
        return;
    }
    a.name = QFileInfo(file).fileName();
    a.mimeType = QMimeDatabase().mimeTypeForFile(file.fileName()).name();
    a.data = file.readAll();
    QByteArray format;
    if (a.mimeType == QLatin1String("image/jpeg")) {
        format = "jpeg";
    } else if (a.mimeType == QLatin1String("image/png")) {
        format = "png";
    } else if (a.mimeType == QLatin1String("image/webp")) {
        format = "webp";
    }
    if (!format.isEmpty()) {
        const QByteArray clean = cleanPhoto(a.data, format);
        if (!clean.isEmpty()) {
            a.data = clean;
            a.photoCleaned = true;
        }
    } else if (a.mimeType.startsWith(QLatin1String("image/")) && a.mimeType != QLatin1String("image/gif")
               && a.mimeType != QLatin1String("image/svg+xml")) {
        // Other photo formats (HEIC from iPhones, TIFF, RAW) go as JPEG,
        // the one way to be sure their location goes too.
        const QByteArray clean = cleanPhoto(a.data, "jpeg", QByteArray());
        if (!clean.isEmpty()) {
            a.data = clean;
            a.mimeType = QStringLiteral("image/jpeg");
            a.name = QFileInfo(a.name).completeBaseName() + QStringLiteral(".jpg");
            a.photoCleaned = true;
        }
    }
    a.photoUncleaned = a.mimeType.startsWith(QLatin1String("image/")) && !a.photoCleaned && a.mimeType != QLatin1String("image/gif")
        && a.mimeType != QLatin1String("image/svg+xml");
    a.thumbnail = Previews::thumbnail(a.data, a.mimeType);
}

// For a file that came with a draft or a forwarded message, already in and
// read by the GUI thread, so only the picture is made on the worker.
void Composer::makeThumbnail(const std::shared_ptr<Attachment> &slot)
{
    if (!Previews::hasThumbnail(slot->mimeType)) {
        return;
    }
    composePool()->start([slot, data = slot->data, mime = slot->mimeType, draft = m_draft]() {
        const QString picture = Previews::thumbnail(data, mime);
        onGuiThread([slot, draft, picture]() {
            slot->thumbnail = picture;
            if (Composer *owner = draft->owner; owner && !picture.isEmpty() && owner->m_attachments.contains(slot)) {
                Q_EMIT owner->attachmentsChanged();
            }
        });
    });
}

QUrl Composer::previewFile(int index) const
{
    if (index < 0 || index >= m_attachments.size() || !m_attachments[index]->ready) {
        return {};
    }
    const QString path = Previews::place(m_attachments[index]->name, m_attachments[index]->data, m_encrypt || m_quotesEncrypted);
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

void Composer::openAttachment(int index) const
{
    if (const QUrl file = previewFile(index); !file.isEmpty()) {
        QDesktopServices::openUrl(file);
    }
}

void Composer::removeAttachment(int index)
{
    if (index >= 0 && index < m_attachments.size()) {
        m_attachments.removeAt(index);
        Q_EMIT attachmentsChanged();
        touch();
    }
}

void Composer::flushDraft()
{
    m_draftTimer.stop();
    if (!m_started) {
        return;
    }
    if (m_dirty) {
        m_draft->flushWanted = true;
        saveDraft();
        return;
    }
    if (m_draft->building > 0) {
        m_draft->flushWanted = true;
        return;
    }
    upload(m_draft, true);
}

void Composer::takeOver(Composer *from)
{
    if (!from || from == this) {
        return;
    }
    stopProtecting();
    from->stopProtecting();
    m_draftTimer.stop();
    m_accountId = from->m_accountId;
    m_fromAddress = from->m_fromAddress;
    m_replyTo = from->m_replyTo;
    m_importance = from->m_importance;
    m_readReceipt = from->m_readReceipt;
    m_deliveryReceipt = from->m_deliveryReceipt;
    m_to = from->m_to;
    m_cc = from->m_cc;
    m_bcc = from->m_bcc;
    m_subject = from->m_subject;
    m_bodyHtml = from->m_bodyHtml;
    m_bodyText = from->m_bodyText;
    m_quoteHeader = from->m_quoteHeader;
    m_quote = from->m_quote;
    m_originalHtml = from->m_originalHtml;
    m_inReplyTo = from->m_inReplyTo;
    m_references = from->m_references;
    m_calendarReply = from->m_calendarReply;
    m_autoReply = from->m_autoReply;
    m_sign = from->m_sign;
    m_encrypt = from->m_encrypt;
    m_quotesEncrypted = from->m_quotesEncrypted;
    m_protected.reset();
    m_missingKeys = from->m_missingKeys;
    m_uncheckedKeys = from->m_uncheckedKeys;
    m_needsKey = from->m_needsKey;
    m_saidUnsaved = from->m_saidUnsaved;
    m_attachments = from->m_attachments;
    m_savedAt = from->m_savedAt;
    m_started = from->m_started;
    m_dirty = from->m_dirty;
    // The draft itself moves too, with any copy still being filed, so it
    // isn't saved twice.
    if (m_draft->owner == this) {
        m_draft->owner.clear();
    }
    m_draft = from->m_draft;
    m_draft->owner = this;
    const bool pending = from->m_draftTimer.isActive();
    from->m_draftTimer.stop();
    from->m_started = false;
    from->m_dirty = false;
    from->m_attachments.clear();
    from->newDraft();
    if (pending) {
        m_draftTimer.start();
    }
    Q_EMIT protectionChanged();
    Q_EMIT keysChanged();
    Q_EMIT changed();
    Q_EMIT attachmentsChanged();
    Q_EMIT savedAtChanged();
}

void Composer::park(const QString &key)
{
    if (!m_started || key.isEmpty()) {
        return;
    }
    flushDraft();
    auto *keeper = new Composer(MailEngine::instance());
    keeper->takeOver(this);
    if (Composer *old = parkedReplies().take(key)) {
        old->deleteLater();
    }
    parkedReplies().insert(key, keeper);
    Q_EMIT ParkedReplies::instance()->changed();
}

bool Composer::resume(const QString &key)
{
    if (!parkedReplies().contains(key)) {
        return false;
    }
    QPointer<Composer> keeper = parkedReplies().take(key);
    Q_EMIT ParkedReplies::instance()->changed();
    if (!keeper || !keeper->m_started || keeper->m_draft->finished) {
        return false;
    }
    if (m_started) {
        flushDraft();
    }
    takeOver(keeper);
    keeper->deleteLater();
    return true;
}

void Composer::touch()
{
    if (m_started && !m_sending) {
        m_dirty = true;
        m_draftTimer.start();
    }
}

Composer::Parts Composer::parts() const
{
    Parts p;
    p.accountId = m_accountId;
    if (const Account *account = MailEngine::instance()->accountData(m_accountId)) {
        p.accountName = account->fullName;
        p.accountEmail = account->email;
        p.fromAllowed = !m_fromAddress.trimmed().isEmpty() && MailEngine::instance()->fromAddresses(m_accountId).contains(m_fromAddress);
    }
    p.fromAddress = m_fromAddress;
    p.replyTo = m_replyTo;
    p.importance = m_importance;
    p.to = m_to;
    p.cc = m_cc;
    p.bcc = m_bcc;
    p.subject = m_subject;
    p.bodyHtml = m_bodyHtml;
    p.bodyText = m_bodyText;
    p.quoteHeader = m_quoteHeader;
    p.quote = m_quote;
    p.originalHtml = m_originalHtml;
    p.inReplyTo = m_inReplyTo;
    p.references = m_references;
    p.calendarReply = m_calendarReply;
    p.readReceipt = m_readReceipt;
    p.deliveryReceipt = m_deliveryReceipt;
    p.autoReply = m_autoReply;
    p.plainOnly = QSettings().value(QStringLiteral("writing/plain"), false).toBool();
    p.sign = m_sign;
    p.encrypt = m_encrypt;
    p.quotesEncrypted = m_quotesEncrypted;
    p.noteChoices = m_sign || startsWith(m_accountId, QStringLiteral("sign")) || startsWith(m_accountId, QStringLiteral("encrypt"));
    p.attachments = m_attachments;
    return p;
}

QString Composer::ownAddress(const Parts &p)
{
    return p.fromAllowed ? bareAddresses(p.fromAddress).value(0) : p.accountEmail.toLower();
}

QByteArray Composer::build(const Parts &p, bool draft, int *cleanedPhotos)
{
    CamelMimeMessage *message = compose(p, draft, cleanedPhotos);
    QByteArray out;
    if (draft && (p.encrypt || p.quotesEncrypted)) {
        Crypt::Order order;
        order.encrypt = true;
        order.draft = true;
        order.from = ownAddress(p);
        order.draftState = QByteArray("sign=") + (p.sign ? "1" : "0") + "; encrypt=" + (p.encrypt ? "1" : "0") + "; quotes=" + (p.quotesEncrypted ? "1" : "0");
        out = Crypt::seal(message, order).message;
    } else {
        GByteArray *bytes = g_byte_array_new();
        CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
        camel_data_wrapper_write_to_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr);
        out = QByteArray(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
        g_object_unref(stream);
    }
    g_object_unref(message);
    return out;
}

CamelMimeMessage *Composer::compose(const Parts &p, bool draft, int *cleanedPhotos)
{
    const bool account = !p.accountEmail.isEmpty();
    CamelMimeMessage *message = camel_mime_message_new();
    CamelInternetAddress *from = camel_internet_address_new();
    if (!p.fromAddress.trimmed().isEmpty() && account && p.fromAllowed) {
        camel_address_unformat(CAMEL_ADDRESS(from), p.fromAddress.toUtf8().constData());
    } else if (account) {
        camel_internet_address_add(from, p.accountName.toUtf8().constData(), p.accountEmail.toUtf8().constData());
    }
    camel_mime_message_set_from(message, from);
    if (!p.replyTo.trimmed().isEmpty()) {
        CamelInternetAddress *replyTo = addresses(p.replyTo);
        camel_mime_message_set_reply_to(message, replyTo);
        g_object_unref(replyTo);
    }
    // Read and delivery receipts go back to the address sending.
    gchar *self = camel_address_encode(CAMEL_ADDRESS(from));
    if (p.readReceipt && self) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "Disposition-Notification-To", self);
    }
    if (p.deliveryReceipt && self) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "Return-Receipt-To", self);
    }
    g_free(self);
    g_object_unref(from);
    // Importance as Outlook writes it, and the older X-Priority others read.
    if (p.importance == QLatin1String("high")) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "Importance", "high");
        camel_medium_set_header(CAMEL_MEDIUM(message), "X-Priority", "1");
    } else if (p.importance == QLatin1String("low")) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "Importance", "low");
        camel_medium_set_header(CAMEL_MEDIUM(message), "X-Priority", "5");
    }
    for (const auto &[type, text] : {std::pair{CAMEL_RECIPIENT_TYPE_TO, p.to}, std::pair{CAMEL_RECIPIENT_TYPE_CC, p.cc}, std::pair{CAMEL_RECIPIENT_TYPE_BCC, p.bcc}}) {
        CamelInternetAddress *list = addresses(text);
        camel_mime_message_set_recipients(message, type, list);
        g_object_unref(list);
    }
    camel_mime_message_set_subject(message, p.subject.toUtf8().constData());
    camel_mime_message_set_date(message, CAMEL_MESSAGE_DATE_CURRENT, 0);
    // A random id at the sender's own domain: nothing about this PC or the
    // program in it.
    const QString domain = account ? p.accountEmail.section(QLatin1Char('@'), 1) : QStringLiteral("localhost");
    camel_mime_message_set_message_id(message, (QUuid::createUuid().toString(QUuid::Id128) + QLatin1Char('@') + domain).toUtf8().constData());
    if (!p.inReplyTo.isEmpty()) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "In-Reply-To", ('<' + p.inReplyTo.toUtf8() + '>').constData());
        camel_medium_set_header(CAMEL_MEDIUM(message), "References", p.references.toUtf8().constData());
    }
    if (p.autoReply) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "Auto-Submitted", "auto-replied");
    }
    // No X-Mailer: what program wrote the mail is nobody's business.
    if (draft) {
        camel_medium_set_header(CAMEL_MEDIUM(message), "X-Wildos-Draft-Account", p.accountId.toUtf8().constData());
        if (p.noteChoices && !p.encrypt && !p.quotesEncrypted) {
            camel_medium_set_header(CAMEL_MEDIUM(message), "X-Wildos-Draft", p.sign ? "sign=1; encrypt=0" : "sign=0; encrypt=0");
        }
    }

    // Plain and HTML versions of the same words, so every mail program
    // shows them.
    CamelMultipart *alternative = camel_multipart_new();
    camel_data_wrapper_set_mime_type(CAMEL_DATA_WRAPPER(alternative), "multipart/alternative");
    camel_multipart_set_boundary(alternative, nullptr);
    CamelMimePart *plain = textPart(p.bodyText + quotePlain(p.quoteHeader, p.quote), "plain");
    QString html = p.bodyHtml;
    QString quote = quoteHtml(p.quoteHeader, p.quote);
    if (!p.originalHtml.isEmpty()) {
        quote = p.originalHtml;
        // The original's style sheet reaches the whole message, so the
        // paragraphs written here name their own look.
        static const QRegularExpression ours(QStringLiteral(R"re(<(p|li)\b([^>]*?)\bstyle="([^"]*)")re"));
        html.replace(ours, QStringLiteral("<\\1\\2style=\"color:#1c1e24; font-family:'Albert Sans','Segoe UI',Arial,sans-serif; font-size:11pt; \\3\""));
    }
    if (const qsizetype end = html.lastIndexOf(QLatin1String("</body>")); end >= 0) {
        html.insert(end, quote);
    } else {
        html += quote;
    }
    // Pictures in the message (a signature's logo) travel inside it, each a
    // part of its own that the HTML names by Content-ID, as every mail
    // program sends them.
    static const QRegularExpression picture(QStringLiteral("src=\"data:(image/[a-zA-Z0-9.+-]+);base64,([A-Za-z0-9+/=\\s]+)\""));
    QList<QPair<QByteArray, QByteArray>> pictures;
    for (auto m = picture.match(html); m.hasMatch(); m = picture.match(html)) {
        const QByteArray cid = QUuid::createUuid().toString(QUuid::Id128).toLatin1() + "@wildos";
        pictures.append({m.captured(1).toLatin1(), QByteArray::fromBase64(m.captured(2).toLatin1())});
        html.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("src=\"cid:%1\"").arg(QString::fromLatin1(cid)));
        pictures.last().first += QByteArray("\x1f") + cid;
    }
    CamelMimePart *rich = textPart(html, "html");
    camel_multipart_add_part(alternative, plain);
    if (p.plainOnly && p.calendarReply.isEmpty()) {
        // Plain text only, as chosen in Settings, Writing.
    } else if (pictures.isEmpty()) {
        camel_multipart_add_part(alternative, rich);
    } else {
        CamelMultipart *related = camel_multipart_new();
        camel_data_wrapper_set_mime_type(CAMEL_DATA_WRAPPER(related), "multipart/related");
        camel_multipart_set_boundary(related, nullptr);
        camel_multipart_add_part(related, rich);
        for (const auto &[typeAndCid, data] : std::as_const(pictures)) {
            const QList<QByteArray> parts = typeAndCid.split('\x1f');
            CamelMimePart *part = camel_mime_part_new();
            camel_mime_part_set_content(part, data.constData(), data.size(), parts.value(0).constData());
            camel_mime_part_set_content_id(part, parts.value(1).constData());
            camel_mime_part_set_disposition(part, "inline");
            camel_mime_part_set_encoding(part, CAMEL_TRANSFER_ENCODING_BASE64);
            camel_multipart_add_part(related, part);
            g_object_unref(part);
        }
        CamelMimePart *holder = camel_mime_part_new();
        camel_medium_set_content(CAMEL_MEDIUM(holder), CAMEL_DATA_WRAPPER(related));
        camel_multipart_add_part(alternative, holder);
        g_object_unref(holder);
        g_object_unref(related);
    }
    g_object_unref(plain);
    g_object_unref(rich);
    if (!p.calendarReply.isEmpty()) {
        CamelMimePart *calendar = camel_mime_part_new();
        const QByteArray ics = p.calendarReply.toUtf8();
        // A reply, or Propose new time's counter.
        const QByteArray type = ics.contains("METHOD:COUNTER") ? "text/calendar; method=COUNTER; charset=utf-8" : "text/calendar; method=REPLY; charset=utf-8";
        camel_mime_part_set_content(calendar, ics.constData(), ics.size(), type.constData());
        camel_mime_part_set_encoding(calendar, CAMEL_TRANSFER_ENCODING_QUOTEDPRINTABLE);
        camel_multipart_add_part(alternative, calendar);
        g_object_unref(calendar);
    }

    int cleaned = 0;
    if (p.attachments.isEmpty()) {
        camel_medium_set_content(CAMEL_MEDIUM(message), CAMEL_DATA_WRAPPER(alternative));
    } else {
        CamelMultipart *mixed = camel_multipart_new();
        camel_data_wrapper_set_mime_type(CAMEL_DATA_WRAPPER(mixed), "multipart/mixed");
        camel_multipart_set_boundary(mixed, nullptr);
        CamelMimePart *body = camel_mime_part_new();
        camel_medium_set_content(CAMEL_MEDIUM(body), CAMEL_DATA_WRAPPER(alternative));
        camel_multipart_add_part(mixed, body);
        g_object_unref(body);
        for (const auto &slot : p.attachments) {
            const Attachment &a = *slot;
            if (a.failed) {
                continue;
            }
            CamelMimePart *part = camel_mime_part_new();
            camel_mime_part_set_content(part, a.data.constData(), a.data.size(), a.mimeType.toUtf8().constData());
            camel_mime_part_set_filename(part, a.name.toUtf8().constData());
            camel_mime_part_set_disposition(part, "attachment");
            camel_mime_part_set_encoding(part, CAMEL_TRANSFER_ENCODING_BASE64);
            camel_multipart_add_part(mixed, part);
            g_object_unref(part);
            cleaned += a.photoCleaned ? 1 : 0;
        }
        camel_medium_set_content(CAMEL_MEDIUM(message), CAMEL_DATA_WRAPPER(mixed));
        g_object_unref(mixed);
    }
    g_object_unref(alternative);
    if (cleanedPhotos) {
        *cleanedPhotos = cleaned;
    }
    return message;
}

bool Composer::startsWith(const QString &accountId, const QString &what)
{
    return !accountId.isEmpty() && QSettings().value(QStringLiteral("encryption/%1/%2").arg(accountId, what), false).toBool();
}

void Composer::setStartsWith(const QString &accountId, const QString &what, bool on)
{
    QSettings().setValue(QStringLiteral("encryption/%1/%2").arg(accountId, what), on);
}

void Composer::setSign(bool on)
{
    if (on != m_sign) {
        m_sign = on;
        m_protected.reset();
        Q_EMIT protectionChanged();
        touch();
    }
}

void Composer::setEncrypt(bool on)
{
    if (on != m_encrypt) {
        m_encrypt = on;
        m_protected.reset();
        m_saidUnsaved = false;
        Q_EMIT protectionChanged();
        touch();
        if (on) {
            // What was saved in the open goes no further.
            m_draft->pending.clear();
            // A draft filed before this is in Drafts for anyone there to read.
            if (m_started && (!m_draft->uid.isEmpty() || m_draft->uploading)) {
                flushDraft();
            }
        }
    }
}

void Composer::sendFrom(const QString &accountId, const QString &address)
{
    const bool moved = accountId != m_accountId;
    m_accountId = accountId;
    m_fromAddress = address;
    m_protected.reset();
    Q_EMIT changed();
    if (moved && startsWith(accountId, QStringLiteral("sign"))) {
        setSign(true);
    }
    if (moved && startsWith(accountId, QStringLiteral("encrypt"))) {
        setEncrypt(true);
    }
    touch();
}

void Composer::checkKeys(const QStringList &fields)
{
    const int check = ++m_keyCheck;
    if (!needsProtecting()) {
        return;
    }
    QStringList people;
    if (m_encrypt) {
        for (const QString &field : fields) {
            people += bareAddresses(field);
        }
    }
    people.removeDuplicates();
    const QString own = ownAddress(parts());
    QPointer<Composer> self(this);
    QThreadPool::globalInstance()->start([self, check, people, own]() {
        const QList<Crypt::Key> keys = Crypt::keys(QStringList{own} + people);
        QStringList missing, unchecked;
        for (const QString &address : people) {
            // Still being typed.
            if (!address.contains(QLatin1Char('@')) || address == own) {
                continue;
            }
            const Crypt::Key key = Crypt::best(keys, address, false);
            if (key.fingerprint.isEmpty()) {
                missing.append(address);
            } else if (!key.vouchedFor(address)) {
                unchecked.append(address);
            }
        }
        const bool needs = Crypt::best(keys, own, true).fingerprint.isEmpty();
        onGuiThread([self, check, missing, unchecked, needs]() {
            if (self && self->m_keyCheck == check) {
                self->m_missingKeys = missing;
                self->m_uncheckedKeys = unchecked;
                self->m_needsKey = needs;
                Q_EMIT self->keysChanged();
            }
        });
    });
}

QString Composer::failureText(const QString &failure, const QStringList &missing)
{
    if (failure == QLatin1String("unchecked")) {
        return tr("Not sent. You haven't checked the key for %1, so send it from Mail's own window.").arg(missing.join(QStringLiteral(", ")));
    }
    if (failure == QLatin1String("missing")) {
        return tr("Not sent. You don't have a key for %1, so it can't be encrypted for them.").arg(missing.join(QStringLiteral(", ")));
    }
    if (failure == QLatin1String("noOwnKey")) {
        return tr("Not sent. You need a key of your own first: Settings, Accounts, Encryption.");
    }
    if (failure == QLatin1String("stopped")) {
        return tr("Not sent, as the passphrase for your key wasn't given.");
    }
    if (failure == QLatin1String("passphrase")) {
        return tr("Not sent. That isn't the passphrase for your key.");
    }
    if (failure == QLatin1String("locked")) {
        return tr("Not sent. Signing it needs the passphrase for your key, so send it from Mail's own window.");
    }
    if (failure == QLatin1String("noPrompt") || failure == QLatin1String("unavailable")) {
        return tr("Not sent. GnuPG, which signs and encrypts mail, isn't working on this PC.");
    }
    return tr("Not sent. The message couldn't be signed or encrypted.");
}

void Composer::protect(const QStringList &accepted)
{
    seal(accepted, true);
}

void Composer::seal(const QStringList &accepted, bool ask)
{
    if (m_sending) {
        return;
    }
    m_protected.reset();
    if (!check()) {
        Q_EMIT protectFinished(false);
        return;
    }
    // Kept as it is while the prompt is up.
    if (m_dirty) {
        saveDraft();
    }
    m_sending = true;
    m_protecting = true;
    const int turn = ++m_protectRun;
    Q_EMIT sendingChanged();
    Parts p = parts();
    const bool unattended = m_unattended;
    QPointer<Composer> self(this);
    // First behind the files still being read, then where the prompts are.
    composePool()->start([self, p, turn, unattended, accepted, ask]() {
        Crypt::pool()->start([self, p, turn, unattended, accepted, ask]() {
            auto result = std::make_shared<Protected>();
            CamelMimeMessage *message = compose(p, false, &result->cleaned);
            Crypt::Order order;
            order.sign = p.sign;
            order.encrypt = p.encrypt;
            order.unattended = unattended;
            order.accepted = accepted;
            order.from = ownAddress(p);
            order.people = bareAddresses(p.to + QLatin1Char(',') + p.cc);
            for (const QString &address : bareAddresses(p.bcc)) {
                if (!order.people.contains(address)) {
                    order.hidden.append(address);
                }
            }
            const Crypt::Sealed sealed = Crypt::seal(message, order);
            g_object_unref(message);
            if (p.encrypt && !order.hidden.isEmpty()) {
                // Each file says who it goes to (MailEngine::sendOutbox).
                const auto addressed = [](const QStringList &people, const QByteArray &bytes, bool copy) {
                    return "X-Wildos-Envelope: " + (people.isEmpty() ? QByteArray("-") : people.join(QStringLiteral(", ")).toUtf8()) + (copy ? "\nX-Wildos-Copy: yes\n" : "\n") + bytes;
                };
                result->messages.append(addressed(order.people, sealed.message, false));
                for (const auto &[address, bytes] : sealed.copies) {
                    result->messages.append(addressed({address}, bytes, true));
                }
            } else {
                result->messages.append(sealed.message);
            }
            onGuiThread([self, result, sealed, turn, ask]() {
                if (!self || self->m_protectRun != turn) {
                    return;
                }
                self->m_sending = false;
                self->m_protecting = false;
                Q_EMIT self->sendingChanged();
                if (ask && sealed.error == QLatin1String("unchecked")) {
                    Q_EMIT self->uncheckedFound(sealed.unchecked);
                    return;
                }
                if (!sealed.error.isEmpty()) {
                    Q_EMIT self->problem(failureText(sealed.error, sealed.missing + sealed.unchecked));
                    Q_EMIT self->protectFinished(false);
                    return;
                }
                self->m_protected = result;
                Q_EMIT self->protectFinished(true);
            });
        });
    });
}

void Composer::stopProtecting()
{
    ++m_protectRun;
    m_protected.reset();
    if (m_protecting) {
        m_protecting = false;
        m_sending = false;
        Q_EMIT sendingChanged();
    }
}

void Composer::sendProtected(const QDateTime &when, std::function<void(bool)> done)
{
    const auto go = [this, when, done]() {
        done(when.isValid() ? sendAt(when) : send());
    };
    if (!needsProtecting()) {
        go();
        return;
    }
    connect(this, &Composer::protectFinished, this, [go, done](bool ok) {
        if (ok) {
            go();
        } else {
            done(false);
        }
    }, Qt::SingleShotConnection);
    // Nobody is at the window to say yes to a key that isn't checked.
    seal({}, false);
}

void Composer::attachKey()
{
    const QString own = ownAddress(parts());
    QPointer<Composer> self(this);
    QThreadPool::globalInstance()->start([self, own]() {
        const Crypt::Key key = Crypt::best(Crypt::keys({own}), own, true);
        const QByteArray bytes = key.fingerprint.isEmpty() ? QByteArray() : Crypt::exported(key.fingerprint);
        onGuiThread([self, key, bytes]() {
            if (!self) {
                return;
            }
            if (bytes.isEmpty()) {
                self->m_needsKey = true;
                Q_EMIT self->keysChanged();
                Q_EMIT self->problem(tr("You don't have a key for this address yet. Make one in Settings, Accounts, Encryption."));
                return;
            }
            auto slot = std::make_shared<Attachment>();
            slot->name = QStringLiteral("OpenPGP_0x%1.asc").arg(key.fingerprint.right(16));
            slot->mimeType = QStringLiteral("application/pgp-keys");
            slot->data = bytes;
            slot->ready = true;
            self->m_attachments.append(slot);
            Q_EMIT self->attachmentsChanged();
            self->touch();
        });
    });
}

bool Composer::carriesFiles() const
{
    return std::any_of(m_attachments.cbegin(), m_attachments.cend(), [](const auto &a) {
        return !a->failed;
    });
}

// The words people say a file is attached with, in the languages Wild OS
// speaks: whichever one the message is in, not the one Mail is shown in.
bool Composer::mentionsFiles(const QString &words)
{
    static const QRegularExpression said(
        QStringLiteral(R"((?<!\pL)(?:attached(?!\s+to\b)|attachments?\b|attaching|i(?:'ve| have) enclosed|enclosed (?:is|are|please)|anbei|angehängt|im anhang|beigefügt|adjunt[oa]s?\b|adjuntamos|)"
                       R"(pièces? jointes?|ci-joint|en pj\b|allegat[oaie]\b|in allegato|em anexo|anex[oa]s?\b|anexei|bijlagen?\b|bijgevoegd|bifoga[dtr]|vedhæft|vedlagt|vedlegg|liitteenä|oheisena|)"
                       R"(załącz|w załączeniu|v příloze|přilože|přikládám|v prílohe|prilože|prikladám|mellékel|csatol(?:t|va|om)|ataşat|atașat|atașez|во вложении|вложени|прикреп|прилага|прикаче|вкладенн|у вкладенні|долуча|)"
                       R"(v prilogi|u privitku|u prilogu|συνημμέν|επισυνάπτ|ekte\b|ekteki|ilişikte|đính kèm|terlampir|lampiran|dilampirkan|مرفق|المرفق|پیوست|ضمیمه|מצורף|מצורפ|संलग्न|সংযুক্ত|இணைக்கப்பட்ட))"
                       R"(|附件|附上|附檔|添付|첨부|แนบ)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return said.match(words).hasMatch();
}

bool Composer::check()
{
    if (m_to.trimmed().isEmpty() && m_cc.trimmed().isEmpty() && m_bcc.trimmed().isEmpty()) {
        Q_EMIT problem(tr("Add someone to send this to."));
        return false;
    }
    for (const QString &field : {m_to, m_cc, m_bcc, m_replyTo}) {
        QString bad;
        if (!validAddresses(field, &bad)) {
            Q_EMIT problem(tr("\"%1\" doesn't look like an email address.").arg(bad));
            return false;
        }
    }
    if (!MailEngine::instance()->accountData(m_accountId)) {
        Q_EMIT problem(tr("Add an account to send mail from."));
        return false;
    }
    return true;
}

bool Composer::queue(const QDateTime &when, std::shared_ptr<SendTicket> *ticketOut)
{
    if (!check()) {
        return false;
    }
    const std::shared_ptr<Protected> sealed = std::exchange(m_protected, {});
    // The last word on it: nothing meant to be signed or encrypted goes out
    // any other way.
    if (needsProtecting() && !sealed) {
        Q_EMIT problem(failureText({}, {}));
        return false;
    }
    m_draftTimer.stop();
    m_sending = true;
    Q_EMIT sendingChanged();
    MailEngine *engine = MailEngine::instance();
    QStringList everyone;
    for (const QString &field : {m_to, m_cc, m_bcc}) {
        everyone << field.split(QLatin1Char(','), Qt::SkipEmptyParts);
    }
    engine->rememberRecipients(everyone);
    auto ticket = std::make_shared<SendTicket>();
    ticket->accountId = m_accountId;
    if (ticketOut) {
        *ticketOut = ticket;
    }
    // The draft goes once the message is safely in the Outbox, and a copy
    // still being filed is deleted when it lands.
    std::shared_ptr<Draft> draft = m_draft;
    draft->finished = true;
    draft->owner.clear();
    const Parts p = parts();
    ++sendsInFlight();
    composePool()->start([p, when, ticket, draft, sealed]() {
        int cleaned = sealed ? sealed->cleaned : 0;
        const QList<QByteArray> messages = sealed ? sealed->messages : QList<QByteArray>{build(p, false, &cleaned)};
        onGuiThread([messages, cleaned, when, ticket, draft]() {
            --sendsInFlight();
            // Sent or stopped by Undo, which files it afresh: the old draft
            // goes either way.
            deleteDraftIn(draft->uidAccount, draft->uid);
            removeLocal(draft);
            if (ticket->cancelled) {
                return;
            }
            MailEngine *engine = MailEngine::instance();
            engine->countCleanedPhotos(cleaned);
            ticket->fileNames = engine->queueOutboxCopies(ticket->accountId, messages, when);
            ticket->queued = true;
            if (!when.isValid()) {
                engine->sendOutbox();
            }
        });
    });
    newDraft();
    m_started = false;
    m_dirty = false;
    m_sending = false;
    Q_EMIT sendingChanged();
    Q_EMIT sent();
    return true;
}

bool Composer::send()
{
    m_undo.reset();
    return queue({}, nullptr);
}

bool Composer::sendAt(const QDateTime &when)
{
    m_undo.reset();
    return queue(when.isValid() ? when : QDateTime::currentDateTime(), nullptr);
}

bool Composer::sendWithUndo(int delaySeconds)
{
    if (delaySeconds <= 0) {
        return send();
    }
    Snapshot snap{m_accountId, m_fromAddress, m_replyTo, m_importance, m_to, m_cc, m_bcc, m_subject, m_bodyHtml, m_bodyText, m_quoteHeader,
                  m_quote, m_originalHtml, m_inReplyTo, m_references, m_readReceipt, m_deliveryReceipt, m_attachments, {},
                  m_sign, m_encrypt, m_quotesEncrypted};
    if (!queue(QDateTime::currentDateTime().addSecs(delaySeconds), &snap.ticket)) {
        return false;
    }
    m_undo = snap;
    return true;
}

void Composer::applySnapshot(const Snapshot &snap)
{
    m_accountId = snap.accountId;
    m_fromAddress = snap.fromAddress;
    m_replyTo = snap.replyTo;
    m_importance = snap.importance;
    m_readReceipt = snap.readReceipt;
    m_deliveryReceipt = snap.deliveryReceipt;
    m_to = snap.to;
    m_cc = snap.cc;
    m_bcc = snap.bcc;
    m_subject = snap.subject;
    m_bodyHtml = snap.bodyHtml;
    m_bodyText = snap.bodyText;
    m_quoteHeader = snap.quoteHeader;
    m_quote = snap.quote;
    m_originalHtml = snap.originalHtml;
    m_inReplyTo = snap.inReplyTo;
    m_references = snap.references;
    m_attachments = snap.attachments;
    m_sign = snap.sign;
    m_encrypt = snap.encrypt;
    m_quotesEncrypted = snap.quotesEncrypted;
    m_protected.reset();
    Q_EMIT protectionChanged();
    m_savedAt.clear();
    if (m_draft->owner == this) {
        m_draft->owner.clear();
    }
    newDraft();
    m_started = true;
}

// Stops the message sent with Undo: still being built, or waiting in the
// Outbox.
bool Composer::takeBack()
{
    if (!m_undo || !m_undo->ticket) {
        m_undo.reset();
        return false;
    }
    const std::shared_ptr<SendTicket> ticket = m_undo->ticket;
    if (!ticket->queued) {
        ticket->cancelled = true;
        return true;
    }
    // One name stands for all the copies.
    const bool taken = MailEngine::instance()->cancelOutbox(ticket->accountId, ticket->fileNames.value(0));
    if (!taken) {
        m_undo.reset();
    }
    return taken;
}

bool Composer::undoSend()
{
    if (!takeBack()) {
        return false;
    }
    const Snapshot snap = *m_undo;
    m_undo.reset();
    applySnapshot(snap);
    Q_EMIT changed();
    Q_EMIT attachmentsChanged();
    Q_EMIT savedAtChanged();
    Q_EMIT restored();
    // Filed as a draft straight away, so it is safe even if Mail closes.
    m_dirty = true;
    flushDraft();
    return true;
}

bool Composer::undoSendToDrafts()
{
    if (!takeBack()) {
        return false;
    }
    // A new message is open in this composer, so the stopped one is filed
    // in Drafts by a composer of its own rather than taking its place.
    auto *other = new Composer(MailEngine::instance());
    other->applySnapshot(*m_undo);
    m_undo.reset();
    connect(other, &Composer::savedAtChanged, other, &QObject::deleteLater);
    other->m_dirty = true;
    other->flushDraft();
    return true;
}

QVariantList Composer::templates() const
{
    return QSettings().value(QStringLiteral("mail/templates")).toList();
}

void Composer::saveTemplate(const QString &name, const QString &subject, const QString &html)
{
    QVariantList list = templates();
    list.append(QVariantMap{{QStringLiteral("id"), QUuid::createUuid().toString(QUuid::Id128)},
                            {QStringLiteral("name"), name.trimmed().isEmpty() ? tr("Template") : name.trimmed()},
                            {QStringLiteral("subject"), subject},
                            {QStringLiteral("html"), html}});
    QSettings().setValue(QStringLiteral("mail/templates"), list);
    Q_EMIT templatesChanged();
}

void Composer::removeTemplate(const QString &id)
{
    QVariantList list = templates();
    list.removeIf([&id](const QVariant &t) {
        return t.toMap().value(QStringLiteral("id")).toString() == id;
    });
    QSettings().setValue(QStringLiteral("mail/templates"), list);
    Q_EMIT templatesChanged();
}

void Composer::discard()
{
    m_draftTimer.stop();
    m_draft->finished = true;
    m_draft->owner.clear();
    deleteDraftIn(m_draft->uidAccount, m_draft->uid);
    removeLocal(m_draft);
    newDraft();
    m_started = false;
    m_dirty = false;
}

QString Composer::localDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/unsent-drafts");
}

// Saves the draft on this PC, built on the worker from what the window has
// now; upload() takes it to the server.
void Composer::saveDraft()
{
    m_draftTimer.stop();
    if (!m_started || m_accountId.isEmpty()) {
        return;
    }
    Q_EMIT aboutToSave();
    m_dirty = false;
    std::shared_ptr<Draft> draft = m_draft;
    const Parts p = parts();
    const QString file = localDir() + QLatin1Char('/') + draft->localName + QStringLiteral(".eml");
    ++draft->building;
    composePool()->start([p, draft, file]() {
        const QByteArray bytes = build(p, true, nullptr);
        if (bytes.isEmpty()) {
            // Never kept unencrypted instead.
            onGuiThread([draft]() {
                --draft->building;
                draft->flushWanted = false;
                // Nor is what was saved before it was to be encrypted sent on
                // from here, now or at the next start.
                draft->pending.clear();
                removeLocal(draft);
                if (Composer *owner = draft->owner; owner && !std::exchange(owner->m_saidUnsaved, true)) {
                    // The copy in Drafts may be all there is of the words, so
                    // it is left for the writer to delete, and said so.
                    const bool filed = !draft->uid.isEmpty() || draft->uploading;
                    Q_EMIT owner->problem(filed ? tr("Changes to this draft aren't being saved: it's to be encrypted, and you don't have a key of your own for this address. The copy already in Drafts isn't encrypted.")
                                                : tr("This draft isn't being saved: it's to be encrypted, and you don't have a key of your own for this address."));
                }
            });
            return;
        }
        QDir().mkpath(QFileInfo(file).path());
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(bytes);
            out.commit();
        }
        onGuiThread([p, draft, bytes]() {
            --draft->building;
            if (draft->finished) {
                removeLocal(draft);
                return;
            }
            draft->pending = bytes;
            draft->pendingAccount = p.accountId;
            draft->failed = false;
            writeMeta(draft);
            if (Composer *owner = draft->owner) {
                owner->m_savedAt = Formats::time(QDateTime::currentDateTime());
                Q_EMIT owner->savedAtChanged();
            }
            const bool now = draft->flushWanted && draft->building == 0;
            if (now) {
                draft->flushWanted = false;
            }
            upload(draft, now);
        });
    });
}

// Files the newest draft on the server in place of the copy there: at once
// when forced, otherwise no sooner than uploadEveryMs after the last one.
void Composer::upload(const std::shared_ptr<Draft> &draft, bool force)
{
    if (draft->uploading) {
        draft->uploadAgain = true;
        draft->forceUpload = draft->forceUpload || force;
        return;
    }
    if (draft->pending.isEmpty() || draft->finished) {
        return;
    }
    if (!force && draft->lastUpload.isValid() && draft->lastUpload.elapsed() < uploadEveryMs) {
        if (!draft->uploadScheduled) {
            draft->uploadScheduled = true;
            QTimer::singleShot(uploadEveryMs - draft->lastUpload.elapsed(), QCoreApplication::instance(), [draft]() {
                draft->uploadScheduled = false;
                upload(draft, false);
            });
        }
        return;
    }
    const QByteArray bytes = std::exchange(draft->pending, {});
    const QString account = draft->pendingAccount;
    const QString previous = draft->uid;
    const QString previousAccount = draft->uidAccount;
    draft->uploading = true;
    draft->lastUpload.start();
    auto uid = std::make_shared<QString>();
    auto ok = std::make_shared<bool>(false);
    MailEngine *engine = MailEngine::instance();
    engine->run([engine, account, bytes, previous, previousAccount, uid, ok]() {
        CamelFolder *drafts = engine->roleFolderSync(account, QStringLiteral("drafts"), nullptr);
        if (!drafts) {
            return;
        }
        CamelMimeMessage *message = camel_mime_message_new();
        CamelStream *stream = camel_stream_mem_new_with_buffer(bytes.constData(), bytes.size());
        camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr);
        g_object_unref(stream);
        CamelMessageInfo *info = camel_message_info_new(nullptr);
        camel_message_info_set_flags(info, CAMEL_MESSAGE_DRAFT | CAMEL_MESSAGE_SEEN, CAMEL_MESSAGE_DRAFT | CAMEL_MESSAGE_SEEN);
        gchar *appended = nullptr;
        *ok = camel_folder_append_message_sync(drafts, message, info, &appended, nullptr, nullptr);
        *uid = str(appended);
        g_free(appended);
        g_object_unref(info);
        g_object_unref(message);
        // From another account since: the old copy is in that one's Drafts.
        if (*ok && !previous.isEmpty() && (previousAccount.isEmpty() || previousAccount == account)) {
            camel_folder_set_message_flags(drafts, previous.toUtf8().constData(), CAMEL_MESSAGE_DELETED, CAMEL_MESSAGE_DELETED);
        }
        camel_folder_synchronize_sync(drafts, TRUE, nullptr, nullptr);
    }, [draft, bytes, account, previous, previousAccount, uid, ok]() {
        draft->uploading = false;
        if (!*ok) {
            // Offline or refused: kept on this PC, tried again with the next
            // change, on close, or at the next start.
            if (draft->pending.isEmpty()) {
                draft->pending = bytes;
                draft->pendingAccount = account;
            }
            draft->failed = true;
            draft->uploadAgain = false;
            draft->forceUpload = false;
            return;
        }
        if (!previous.isEmpty() && !previousAccount.isEmpty() && previousAccount != account) {
            deleteDraftIn(previousAccount, previous);
        }
        if (draft->finished) {
            deleteDraftIn(account, *uid);
            removeLocal(draft);
            return;
        }
        draft->uid = *uid;
        draft->uidAccount = account;
        if (draft->pending.isEmpty() && draft->building == 0) {
            removeLocal(draft);
        } else {
            writeMeta(draft);
        }
        if (draft->uploadAgain) {
            const bool force = draft->forceUpload;
            draft->uploadAgain = false;
            draft->forceUpload = false;
            upload(draft, force);
        } else if (!draft->pending.isEmpty()) {
            upload(draft, false);
        }
    });
}

// Beside the saved draft: which copy on the server it replaces.
void Composer::writeMeta(const std::shared_ptr<Draft> &draft)
{
    QSaveFile meta(localDir() + QLatin1Char('/') + draft->localName + QStringLiteral(".replaces"));
    if (meta.open(QIODevice::WriteOnly)) {
        meta.write((draft->uidAccount + QLatin1Char('\n') + draft->uid + QLatin1Char('\n')).toUtf8());
        meta.commit();
    }
}

void Composer::removeLocal(const std::shared_ptr<Draft> &draft)
{
    const QString base = localDir() + QLatin1Char('/') + draft->localName;
    QFile::remove(base + QStringLiteral(".eml"));
    QFile::remove(base + QStringLiteral(".replaces"));
}

void Composer::recoverDrafts()
{
    QSet<QString> open;
    for (const std::weak_ptr<void> &w : std::as_const(openDrafts())) {
        if (auto d = std::static_pointer_cast<Draft>(w.lock())) {
            open.insert(d->localName);
        }
    }
    const QDir dir(localDir());
    for (const QFileInfo &file : dir.entryInfoList({QStringLiteral("*.eml")}, QDir::Files)) {
        const QString name = file.completeBaseName();
        if (open.contains(name)) {
            continue;
        }
        QFile eml(file.filePath());
        if (!eml.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray bytes = eml.readAll();
        static const QRegularExpression header(QStringLiteral("^X-Wildos-Draft-Account:\\s*(\\S+)"),
                                               QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
        const QString account = header.match(QString::fromUtf8(bytes.left(65536))).captured(1);
        if (account.isEmpty() || !MailEngine::instance()->accountData(account)) {
            continue;
        }
        QFile meta(dir.filePath(name + QStringLiteral(".replaces")));
        QStringList replaces;
        if (meta.open(QIODevice::ReadOnly)) {
            replaces = QString::fromUtf8(meta.readAll()).split(QLatin1Char('\n'));
        }
        auto draft = std::make_shared<Draft>();
        draft->localName = name;
        draft->pending = bytes;
        draft->pendingAccount = account;
        draft->uidAccount = replaces.value(0);
        draft->uid = replaces.value(1);
        track(draft);
        upload(draft, true);
    }
}

// Quitting (or the session ending) files every draft on the server first.
// The event loop has stopped, so the work is waited on here.
void Composer::flushAll()
{
    for (Composer *c : std::as_const(liveComposers())) {
        c->flushDraft();
    }
    QSet<Draft *> tried;
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 15000) {
        bool busy = sendsInFlight() > 0;
        for (const std::weak_ptr<void> &w : std::as_const(openDrafts())) {
            auto d = std::static_pointer_cast<Draft>(w.lock());
            if (!d || d->finished) {
                continue;
            }
            if (d->building > 0 || d->uploading) {
                busy = true;
            } else if (!d->pending.isEmpty() && !tried.contains(d.get())) {
                tried.insert(d.get());
                upload(d, true);
                busy = true;
            }
        }
        if (!busy) {
            break;
        }
        QEventLoop loop;
        QTimer::singleShot(30, &loop, &QEventLoop::quit);
        loop.exec();
    }
}

void Composer::deleteDraftIn(const QString &account, const QString &uid)
{
    if (uid.isEmpty() || account.isEmpty()) {
        return;
    }
    MailEngine *engine = MailEngine::instance();
    engine->run([engine, account, uid]() {
        if (CamelFolder *drafts = engine->roleFolderSync(account, QStringLiteral("drafts"), nullptr)) {
            camel_folder_set_message_flags(drafts, uid.toUtf8().constData(), CAMEL_MESSAGE_DELETED, CAMEL_MESSAGE_DELETED);
            camel_folder_synchronize_sync(drafts, TRUE, nullptr, nullptr);
        }
    });
}
