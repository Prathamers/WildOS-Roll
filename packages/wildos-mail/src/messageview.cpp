#include "messageview.h"
#include "attachmentpreview.h"
#include "crypt.h"

#include "htmlview.h"
#include "quoted.h"
#include "mailnetwork.h"
#include "formats.h"
#include "searchindex.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMimeData>
#include <QLocale>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QTextDocumentFragment>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <camel/camel.h>

#include "mailengine.h"
#include "peopleengine.h"

namespace
{
QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QByteArray decoded(CamelDataWrapper *wrapper)
{
    GByteArray *bytes = g_byte_array_new();
    CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
    camel_data_wrapper_decode_to_stream_sync(wrapper, stream, nullptr, nullptr);
    QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
    g_object_unref(stream);
    return out;
}

QString textOf(CamelMimePart *part)
{
    CamelDataWrapper *content = camel_medium_get_content(CAMEL_MEDIUM(part));
    const QByteArray bytes = decoded(content);
    const char *charset = camel_content_type_param(camel_mime_part_get_content_type(part), "charset");
    QStringDecoder decoder(charset && *charset ? charset : "UTF-8");
    if (!decoder.isValid()) {
        decoder = QStringDecoder(QStringDecoder::Utf8);
    }
    QString text = decoder(bytes);
    if (decoder.hasError() && (!charset || !*charset)) {
        text = QString::fromLatin1(bytes);
    }
    return text;
}

QString formatList(CamelInternetAddress *list, QString *addresses)
{
    QStringList names;
    QStringList addrs;
    if (!list) {
        return {};
    }
    for (int i = 0; i < camel_address_length(CAMEL_ADDRESS(list)); ++i) {
        const gchar *n = nullptr;
        const gchar *a = nullptr;
        camel_internet_address_get(list, i, &n, &a);
        names << (n && *n ? str(n) : str(a));
        if (addresses) {
            addrs << (n && *n ? QStringLiteral("%1 <%2>").arg(str(n), str(a)) : str(a));
        }
    }
    if (addresses) {
        *addresses = addrs.join(QStringLiteral(", "));
    }
    return names.join(QStringLiteral(", "));
}

struct Parsed {
    QString html;
    QString plain;
    // An invitation's iCalendar (text/calendar), wherever it was.
    QString calendar;
    QHash<QString, QByteArray> inlineParts;
    struct Att {
        QString name;
        QString mime;
        QByteArray data;
    };
    QList<Att> attachments;
};

void walk(CamelMimePart *part, Parsed &out)
{
    CamelDataWrapper *content = camel_medium_get_content(CAMEL_MEDIUM(part));
    CamelContentType *type = camel_mime_part_get_content_type(part);
    if (!content) {
        return;
    }
    if (CAMEL_IS_MULTIPART(content)) {
        CamelMultipart *multi = CAMEL_MULTIPART(content);
        const guint count = camel_multipart_get_number(multi);
        if (camel_content_type_is(type, "multipart", "alternative")) {
            // The richest version: HTML (possibly with its pictures in a
            // multipart/related), else the last one.
            CamelMimePart *best = nullptr;
            for (guint i = 0; i < count; ++i) {
                CamelMimePart *child = camel_multipart_get_part(multi, i);
                CamelContentType *ct = camel_mime_part_get_content_type(child);
                if (camel_content_type_is(ct, "text", "html") || camel_content_type_is(ct, "multipart", "related")) {
                    best = child;
                }
                if (camel_content_type_is(ct, "text", "plain") && out.plain.isEmpty()) {
                    out.plain = textOf(child);
                }
                // Invitations carry the event as one of the versions.
                if (camel_content_type_is(ct, "text", "calendar") && out.calendar.isEmpty()) {
                    out.calendar = textOf(child);
                }
            }
            if (!best && count > 0) {
                best = camel_multipart_get_part(multi, count - 1);
            }
            if (best) {
                walk(best, out);
            }
            return;
        }
        for (guint i = 0; i < count; ++i) {
            walk(camel_multipart_get_part(multi, i), out);
        }
        return;
    }

    const char *disposition = camel_mime_part_get_disposition(part);
    const bool attached = disposition && g_ascii_strcasecmp(disposition, "attachment") == 0;
    const QString filename = str(camel_mime_part_get_filename(part));
    const QString contentId = str(camel_mime_part_get_content_id(part));
    gchar *simple = camel_content_type_simple(type);
    const QString mime = str(simple).toLower();
    g_free(simple);

    if ((mime == QLatin1String("text/calendar") || mime == QLatin1String("application/ics")) && out.calendar.isEmpty()) {
        out.calendar = textOf(part);
        if (!attached) {
            return;
        }
    }
    if (!attached && mime == QLatin1String("text/html") && out.html.isEmpty()) {
        out.html = textOf(part);
        return;
    }
    if (!attached && mime == QLatin1String("text/plain") && filename.isEmpty() && out.html.isEmpty()) {
        if (out.plain.isEmpty()) {
            out.plain = textOf(part);
        } else {
            out.plain += QStringLiteral("\n\n") + textOf(part);
        }
        return;
    }
    const QByteArray data = decoded(content);
    if (!contentId.isEmpty() && mime.startsWith(QLatin1String("image/"))) {
        out.inlineParts.insert(contentId, data);
        if (!attached) {
            return;
        }
    }
    QString name = filename;
    if (name.isEmpty()) {
        if (CAMEL_IS_MIME_MESSAGE(content)) {
            name = str(camel_mime_message_get_subject(CAMEL_MIME_MESSAGE(content))) + QStringLiteral(".eml");
        } else {
            const QMimeType t = QMimeDatabase().mimeTypeForName(mime);
            name = MessageView::tr("Attachment") + (t.isValid() && !t.preferredSuffix().isEmpty() ? QLatin1Char('.') + t.preferredSuffix() : QString());
        }
    }
    out.attachments.append({name, mime, data});
}

const QRegularExpression &remoteImageRe()
{
    static const QRegularExpression re(QStringLiteral(R"(<img\b[^>]*?\bsrc\s*=\s*["']?(https?://[^"'\s>]+)[^>]*>)"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re;
}

// What gives a web picture away as a tracker: one or two pixels in size,
// hidden, or an address shaped like the open-tracking services'.
bool trackerTag(const QString &tag, const QString &url)
{
    static const QRegularExpression tiny(QStringLiteral(R"(\b(width|height)\s*=\s*["']?[0-2](px)?["'\s>/])"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tinyStyle(QStringLiteral(R"((width|height)\s*:\s*[0-2]px|display\s*:\s*none|visibility\s*:\s*hidden)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression trackUrl(QStringLiteral(R"((/open(\.gif|\.php|\.aspx)?(\?|/|$)|/track(ing)?/|/pixel|/beacon|/wf/open|/e/o/|/o\.gif|mailtrack|list-manage\.com/track|/emimp/|/imp\?))"),
                                             QRegularExpression::CaseInsensitiveOption);
    return tiny.match(tag).hasMatch() || tinyStyle.match(tag).hasMatch() || trackUrl.match(url).hasMatch();
}

QString stripActive(QString html)
{
    static const QRegularExpression blocks(QStringLiteral(R"(<(script|iframe|object|embed|frameset|applet)\b.*?</\1\s*>)"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression singles(QStringLiteral(R"(<(script|iframe|object|embed|link|meta|base)\b[^>]*>)"), QRegularExpression::CaseInsensitiveOption);
    html.remove(blocks);
    html.remove(singles);
    return html;
}

// Mail that paints its own page, the body or its layout tables, was designed
// on white, so it is shown on white. Coloured words alone are not a design:
// Outlook and Gmail colour text in everyday mail, which then reads on the
// window's own colours.
bool designedOnWhite(const QString &html)
{
    static const QRegularExpression bgcolor(QStringLiteral(R"(\bbgcolor\s*=)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression painted(QStringLiteral(R"(<(?:body|table|td|th)\b[^>]*?(?:\bbackground\s*=|\bstyle\s*=\s*["'][^"']*?\bbackground(?:-color|-image)?\s*:\s*+(?!transparent|none|inherit|initial)))"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression sheet(QStringLiteral(R"((?:^|[\s,}>])(?:body|table|td|th)\b[^{}<]*\{[^}]*?\bbackground(?:-color|-image)?\s*:\s*+(?!transparent|none|inherit|initial))"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (bgcolor.match(html).hasMatch() || painted.match(html).hasMatch()) {
        return true;
    }
    static const QRegularExpression style(QStringLiteral(R"(<style\b[^>]*>(.*?)</style\s*>)"),
                                          QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    for (auto it = style.globalMatch(html); it.hasNext();) {
        if (sheet.match(it.next().captured(1)).hasMatch()) {
            return true;
        }
    }
    return false;
}

// Decrypted mail never reaches out to the web, whatever is asked of it
// later: a picture's address is how an altered message sends its words home.
// Its pictures from the web are taken out here, before anything else sees
// them.
QString withoutWeb(const QString &html)
{
    static const QRegularExpression markup(QStringLiteral(R"(<style\b.*?</style\s*>|<(?:"[^"]*"|'[^']*'|[^'">])*>)"),
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    // Base64 has slashes of its own.
    static const QRegularExpression source(QStringLiteral(R"(\b(?:src|srcset|background|poster|data|lowsrc|dynsrc)\s*=\s*(?!["']?data:image/)(?:"[^"]*//[^"]*"|'[^']*//[^']*'|(?!["'])[^\s>]*//[^\s>]*))"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression style(QStringLiteral(R"(url\(\s*(?:["']|&quot;|&#39;)?\s*(?!data:image/|cid:)[^)]*\)|@import[^;}<]*;?)"), QRegularExpression::CaseInsensitiveOption);
    QString out;
    qsizetype done = 0;
    for (auto it = markup.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        out += QStringView(html).mid(done, m.capturedStart() - done);
        QString tag = m.captured();
        if (!remoteImageRe().match(tag).hasMatch()) {
            tag.remove(source).replace(style, QStringLiteral("none"));
            // An address is only for clicking.
            static const QRegularExpression link(QStringLiteral(R"(^<\s*(?:a|area)\b)"), QRegularExpression::CaseInsensitiveOption);
            static const QRegularExpression href(QStringLiteral(R"(\bhref\s*=\s*(?:"[^"]*"|'[^']*'|[^\s>]+))"), QRegularExpression::CaseInsensitiveOption);
            if (!link.match(tag).hasMatch()) {
                tag.remove(href);
            }
            out += tag;
        }
        done = m.capturedEnd();
    }
    out += QStringView(html).mid(done);
    return out;
}

// Message loads have threads of their own, so opening a message never waits
// behind a mailbox download or a calendar refresh on the shared pool.
QThreadPool *loadPool()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool(QCoreApplication::instance());
        p->setMaxThreadCount(2);
        p->setObjectName(QStringLiteral("message loads"));
        return p;
    }();
    return pool;
}

// Whether the selection just moved by keyboard, so a run of arrow presses
// settles before anything is fetched, while a click opens at once.
class InputWatch : public QObject
{
public:
    using QObject::QObject;
    qint64 lastKey = 0;
    bool autoRepeat = false;

    bool eventFilter(QObject *, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::KeyPress:
            lastKey = QDateTime::currentMSecsSinceEpoch();
            autoRepeat = static_cast<QKeyEvent *>(event)->isAutoRepeat();
            break;
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
            lastKey = 0;
            autoRepeat = false;
            break;
        default:
            break;
        }
        return false;
    }

    static InputWatch *instance()
    {
        static InputWatch *watch = [] {
            auto *w = new InputWatch(QCoreApplication::instance());
            QCoreApplication::instance()->installEventFilter(w);
            return w;
        }();
        return watch;
    }

    bool keyDriven() const
    {
        return lastKey > 0 && QDateTime::currentMSecsSinceEpoch() - lastKey < 150;
    }
};

// Messages whose pictures were shown this session, and lists left.
QSet<QString> &picturesShown()
{
    static QSet<QString> keys;
    return keys;
}

QSet<QString> &listsLeft()
{
    static QSet<QString> keys;
    return keys;
}

QStringList trustedPictures(const char *which)
{
    return QSettings().value(QLatin1String("pictures/") + QLatin1String(which)).toStringList();
}

// Senders whose designed mail stays light in dark mode, newest last and
// capped, so the list never grows past a few kilobytes.
QStringList &lightSenders()
{
    static QStringList list = QSettings().value(QStringLiteral("darkMail/lightSenders")).toStringList();
    return list;
}

QImage decodeInline(const QByteArray &bytes)
{
    QImage image = QImage::fromData(bytes);
    if (!image.isNull() && image.format() != QImage::Format_ARGB32_Premultiplied && image.hasAlphaChannel()) {
        image.convertTo(QImage::Format_ARGB32_Premultiplied);
    }
    return image;
}
}

MessageView::MessageView(QObject *parent)
    : QObject(parent)
{
    if (QCoreApplication::instance()) {
        InputWatch::instance();
    }
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, &MessageView::load);
    m_slowTimer.setSingleShot(true);
    m_slowTimer.setInterval(250);
    connect(&m_slowTimer, &QTimer::timeout, this, [this]() {
        if (m_loading) {
            showListHeader();
            m_slow = true;
            Q_EMIT loaded();
        }
    });
}

MessageView::~MessageView()
{
    if (m_stopAsking) {
        *m_stopAsking = true;
    }
    if (m_stop) {
        m_stop->stop();
    }
}

void MessageView::setShowUnprotected(bool show)
{
    if (show != m_showUnprotected && (!show || m_protection.value(QStringLiteral("partial")).toBool())) {
        m_showUnprotected = show;
        reload();
    }
}

void MessageView::setKey(const QString &key)
{
    if (key == m_key) {
        return;
    }
    m_key = key;
    m_showUnprotected = false;
    if (m_stop) {
        m_stop->stop();
        m_stop.reset();
    }
    ++m_generation;
    m_slowTimer.stop();
    m_debounce.stop();
    Q_EMIT keyChanged();
    if (m_key.isEmpty()) {
        clearContent();
        m_shownKey.clear();
        m_ready = false;
        m_slow = false;
        m_error.clear();
        setLoading(false);
        Q_EMIT loaded();
        Q_EMIT showPicturesChanged();
        return;
    }
    setLoading(true);
    // Arrowing through the list: wait for the keys to settle.
    if (InputWatch::instance()->keyDriven() && !m_shownKey.isEmpty()) {
        m_debounce.start();
    } else {
        load();
    }
}

void MessageView::reload()
{
    if (!m_key.isEmpty()) {
        setLoading(true);
        load();
    }
}

void MessageView::setLoading(bool loading)
{
    if (loading != m_loading) {
        m_loading = loading;
        Q_EMIT loadingChanged();
    }
}

void MessageView::setShowPictures(bool show)
{
    if (show != m_showPictures && !(show && isEncrypted())) {
        m_showPictures = show;
        if (show && !m_shownKey.isEmpty()) {
            picturesShown().insert(m_shownKey);
        } else {
            picturesShown().remove(m_shownKey);
        }
        Q_EMIT showPicturesChanged();
    }
}

bool MessageView::picturesTrusted() const
{
    const QString address = m_fromAddress.toLower();
    if (address.isEmpty()) {
        return false;
    }
    return trustedPictures("senders").contains(address) || trustedPictures("domains").contains(senderDomain());
}

void MessageView::trustPictures(bool wholeDomain)
{
    const QString value = wholeDomain ? senderDomain() : m_fromAddress.toLower();
    if (value.isEmpty()) {
        return;
    }
    const QString key = wholeDomain ? QStringLiteral("pictures/domains") : QStringLiteral("pictures/senders");
    QStringList list = QSettings().value(key).toStringList();
    if (!list.contains(value)) {
        list.append(value);
        QSettings().setValue(key, list);
    }
    m_showPictures = false;
    setShowPictures(true);
}

void MessageView::distrustPictures()
{
    QSettings settings;
    for (const char *which : {"senders", "domains"}) {
        const QString key = QLatin1String("pictures/") + QLatin1String(which);
        QStringList list = settings.value(key).toStringList();
        list.removeAll(m_fromAddress.toLower());
        list.removeAll(senderDomain());
        settings.setValue(key, list);
    }
    Q_EMIT showPicturesChanged();
}

bool MessageView::lightSheet() const
{
    return lightSenders().contains(m_fromAddress.toLower());
}

void MessageView::setLightSheet(bool light)
{
    const QString address = m_fromAddress.toLower();
    if (address.isEmpty() || light == lightSheet()) {
        return;
    }
    QStringList &list = lightSenders();
    if (light) {
        list.append(address);
        while (list.size() > 300) {
            list.removeFirst();
        }
    } else {
        list.removeAll(address);
    }
    QSettings().setValue(QStringLiteral("darkMail/lightSenders"), list);
    Q_EMIT lightSheetChanged();
}

bool MessageView::unsubscribed() const
{
    return listsLeft().contains(m_shownKey);
}

void MessageView::clearContent()
{
    m_attachments.clear();
    if (!m_thumbnails.isEmpty()) {
        m_thumbnails.clear();
        Q_EMIT thumbnailsChanged();
    }
    m_calendar.clear();
    m_attachmentData.clear();
    m_inline.clear();
    m_inlineImages.clear();
    m_trackerUrls.clear();
    m_html.clear();
    m_plain.clear();
    m_remoteImages = 0;
    m_trackers = 0;
    m_paper = false;
    m_showPictures = false;
    m_unsubscribeMail.clear();
    m_unsubscribeWeb.clear();
    m_oneClick = false;
    m_receiptTo.clear();
    m_sender = {};
    if (m_stopAsking) {
        *m_stopAsking = true;
        m_stopAsking.reset();
    }
    if (m_stranger) {
        m_stranger = false;
        Q_EMIT senderNoteChanged();
    }
    m_subject.clear();
    m_fromName.clear();
    m_fromAddress.clear();
    m_replyTo.clear();
    m_to.clear();
    m_cc.clear();
    m_toAddresses.clear();
    m_ccAddresses.clear();
    m_bccAddresses.clear();
    m_messageId.clear();
    m_references.clear();
    m_inReplyTo.clear();
    m_importance.clear();
    m_protection.clear();
    m_offeredKey.clear();
    m_outerSubject.clear();
    m_draftState.clear();
    m_date = QDateTime();
}

QString MessageView::senderNote() const
{
    return m_stranger && !SenderCheck::isContact(m_sender.address) ? SenderCheck::note(m_sender) : QString();
}

void MessageView::askAboutSender()
{
    QPointer<MessageView> self(this);
    const QString key = m_shownKey;
    m_stopAsking = SenderCheck::ifStranger(MailEngine::instance(), key, m_sender, [self, key]() {
        if (!self || self->m_shownKey != key) {
            return;
        }
        self->m_stranger = true;
        // The address books may still be on their way.
        PeopleEngine *people = PeopleEngine::instance();
        connect(people, &PeopleEngine::readyChanged, self, &MessageView::senderNoteChanged, Qt::UniqueConnection);
        connect(people, &PeopleEngine::contactsChanged, self, &MessageView::senderNoteChanged, Qt::UniqueConnection);
        Q_EMIT self->senderNoteChanged();
    });
}

// What the list already knows (sender, subject, date), for a message whose
// body is still coming: the header shows at once, as in Outlook.
void MessageView::showListHeader()
{
    clearContent();
    m_error.clear();
    m_ready = false;
    m_shownKey = m_key;
    if (MailEngine *engine = MailEngine::instance()) {
        const QVariantMap info = engine->messageInfo(m_key);
        m_subject = info.value(QStringLiteral("subject")).toString();
        m_fromAddress = info.value(QStringLiteral("address")).toString();
        m_fromName = info.value(QStringLiteral("from")).toString();
        m_date = info.value(QStringLiteral("date")).toDateTime();
    }
    showOpening();
    Q_EMIT showPicturesChanged();
    Q_EMIT lightSheetChanged();
    Q_EMIT receiptChanged();
    Q_EMIT unsubscribedChanged();
}

// Said as soon as it is known, as the passphrase prompt can be up for long.
void MessageView::showOpening()
{
    if (m_opening && !m_ready) {
        m_protection = {{QStringLiteral("encrypted"), true}, {QStringLiteral("failure"), QStringLiteral("opening")},
                        {QStringLiteral("signature"), QString()}, {QStringLiteral("partial"), false}};
    }
}

QString MessageView::date() const
{
    if (!m_date.isValid()) {
        return {};
    }
    return Formats::names().dayName(m_date.date().dayOfWeek(), QLocale::ShortFormat) + QLatin1Char(' ') + Formats::shortDate(m_date.date())
        + QLatin1Char(' ') + Formats::time(m_date);
}

void MessageView::load()
{
    const int generation = ++m_generation;
    m_opening = false;
    m_debounce.stop();
    if (m_key.isEmpty()) {
        setLoading(false);
        return;
    }
    QString accountId, folderName, uid;
    MailEngine *engine = MailEngine::instance();
    // A message kept as a file, attached to another one.
    const QString file = m_key.startsWith(QLatin1String("file:")) ? QUrl(m_key).toLocalFile() : QString();
    if (file.isEmpty() && !MailEngine::splitKey(m_key, &accountId, &folderName, &uid)) {
        setLoading(false);
        return;
    }
    setLoading(true);
    // Nothing on screen to keep: the header from the list shows now.
    if (m_shownKey.isEmpty() || !m_error.isEmpty()) {
        showListHeader();
        Q_EMIT loaded();
    }
    m_slowTimer.start();

    struct Result {
        QString error;
        QString subject, fromName, fromAddress, replyTo, to, cc, toAddresses, ccAddresses, bccAddresses, messageId, references, inReplyTo, importance,
            receiptTo;
        bool receiptAnswered = false;
        QDateTime date;
        Parsed parsed;
        // Made ready here, off the window's thread.
        QString html;
        QString plain;
        bool paper = false;
        int remoteImages = 0;
        QSet<QString> trackerUrls;
        QHash<QString, QImage> images;
        QString unsubscribeMail;
        QString unsubscribeWeb;
        bool oneClick = false;
        SenderCheck::Facts sender;
        QString outerSubject;
        QString draftState;
        Crypt::Reading protection;
        QByteArray offeredKey;
        // The message, while it waits its turn to be decrypted.
        CamelMimeMessage *waiting = nullptr;
    };
    auto result = std::make_shared<Result>();
    const bool outbox = folderName == QLatin1String(".outbox");
    if (m_stop) {
        m_stop->stop();
    }
    m_stop = std::make_shared<Crypt::Stop>();
    const std::shared_ptr<Crypt::Stop> stop = m_stop;
    const bool unattended = m_unattended;
    const bool unprotected = m_showUnprotected;
    auto work = [engine, accountId, folderName, uid, result, outbox, file]() {
        GError *error = nullptr;
        CamelMimeMessage *message = nullptr;
        if (outbox || !file.isEmpty()) {
            message = camel_mime_message_new();
            const QString path = !file.isEmpty() ? file : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/outbox/") + accountId + QLatin1Char('/') + uid;
            CamelStream *stream = camel_stream_fs_new_with_name(path.toUtf8().constData(), O_RDONLY, 0, &error);
            if (!stream || !camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, &error)) {
                g_clear_object(&message);
            }
            g_clear_object(&stream);
        } else if (CamelFolder *folder = engine->folderSync(accountId, folderName, &error)) {
            message = camel_folder_get_message_sync(folder, uid.toUtf8().constData(), nullptr, &error);
            if (message) {
                SearchIndex::instance().noteCached(folder, accountId, folderName, uid);
            }
            result->receiptAnswered = camel_folder_get_message_user_flag(folder, uid.toUtf8().constData(), "$MDNSent");
            // Mail sent from here and drafts never ask.
            const guint32 flags = camel_folder_get_message_flags(folder, uid.toUtf8().constData());
            result->receiptAnswered = result->receiptAnswered || (flags & CAMEL_MESSAGE_DRAFT);
        }
        if (!message) {
            result->error = MailEngine::plainError(error, MessageView::tr("Mail couldn't get it from your email provider. Try again in a moment."));
            g_clear_error(&error);
            return;
        }
        result->subject = str(camel_mime_message_get_subject(message));
        CamelInternetAddress *from = camel_mime_message_get_from(message);
        if (from && camel_address_length(CAMEL_ADDRESS(from)) > 0) {
            const gchar *n = nullptr;
            const gchar *a = nullptr;
            camel_internet_address_get(from, 0, &n, &a);
            result->fromName = str(n).isEmpty() ? str(a) : str(n);
            result->fromAddress = str(a);
        }
        if (CamelInternetAddress *replyTo = camel_mime_message_get_reply_to(message); replyTo && camel_address_length(CAMEL_ADDRESS(replyTo)) > 0) {
            formatList(replyTo, &result->replyTo);
        }
        result->to = formatList(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_TO), &result->toAddresses);
        result->cc = formatList(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_CC), &result->ccAddresses);
        result->messageId = str(camel_mime_message_get_message_id(message));
        result->references = str(camel_medium_get_header(CAMEL_MEDIUM(message), "References"));
        formatList(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_BCC), &result->bccAddresses);
        result->inReplyTo = str(camel_medium_get_header(CAMEL_MEDIUM(message), "In-Reply-To")).trimmed();
        result->inReplyTo.remove(QLatin1Char('<')).remove(QLatin1Char('>'));
        result->importance = str(camel_medium_get_header(CAMEL_MEDIUM(message), "Importance")).trimmed().toLower();
        // Nothing is asked of, or sent to, whoever wrote an attached message.
        if (!outbox && file.isEmpty()) {
            result->receiptTo = str(camel_medium_get_header(CAMEL_MEDIUM(message), "Disposition-Notification-To")).trimmed();
            // List-Unsubscribe: <mailto:...>, <https://...> in the order the
            // list prefers them.
            static const QRegularExpression item(QStringLiteral(R"(<\s*([^>\s]+)\s*>)"));
            const QString list = str(camel_medium_get_header(CAMEL_MEDIUM(message), "List-Unsubscribe"));
            for (auto it = item.globalMatch(list); it.hasNext();) {
                const QString target = it.next().captured(1);
                if (target.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive) && result->unsubscribeMail.isEmpty()) {
                    result->unsubscribeMail = target;
                } else if ((target.startsWith(QLatin1String("https://"), Qt::CaseInsensitive) || target.startsWith(QLatin1String("http://"), Qt::CaseInsensitive))
                           && result->unsubscribeWeb.isEmpty()) {
                    result->unsubscribeWeb = target;
                }
            }
            const QString post = str(camel_medium_get_header(CAMEL_MEDIUM(message), "List-Unsubscribe-Post"));
            // RFC 8058 one-click is only for https.
            result->oneClick = post.contains(QLatin1String("List-Unsubscribe=One-Click"), Qt::CaseInsensitive)
                && result->unsubscribeWeb.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
        }
        if (!outbox) {
            result->sender = SenderCheck::read(message);
        }
        gint offset = 0;
        const gint64 when = camel_mime_message_get_date(message, &offset);
        result->date = when > 0 ? QDateTime::fromSecsSinceEpoch(when) : QDateTime();
        result->outerSubject = result->subject;
        result->draftState = str(camel_medium_get_header(CAMEL_MEDIUM(message), "X-Wildos-Draft")).trimmed();
        result->offeredKey = Crypt::autocryptKey(str(camel_medium_get_header(CAMEL_MEDIUM(message), "Autocrypt")), result->fromAddress);
        result->waiting = message;
    };
    // What the message shows, once what is protected in it has been opened.
    auto finish = [result, stop, unattended, unprotected, asked = QDateTime::currentDateTimeUtc()](bool concerns) {
        CamelMimeMessage *message = std::exchange(result->waiting, nullptr);
        Crypt::Reading &reading = result->protection;
        if (concerns && unprotected && !unattended) {
            // Only what was sent in the open: nothing is decrypted, so the
            // two are never on screen together.
            reading.partial = true;
        } else if (concerns && !unattended) {
            reading = Crypt::read(message, result->fromAddress, stop, asked);
        } else if (concerns && Crypt::encrypted(message)) {
            reading.encrypted = true;
            reading.failure = QStringLiteral("closed");
        }
        Parsed &p = result->parsed;
        const bool opened = reading.failure.isEmpty();
        if (opened && reading.text) {
            p.plain = *reading.text;
        } else if (opened && reading.content) {
            walk(reading.content.get(), p);
        } else if (opened) {
            walk(CAMEL_MIME_PART(message), p);
        }
        reading.content.reset();
        reading.text.reset();
        g_object_unref(message);
        if (reading.subject && opened) {
            result->subject = *reading.subject;
        }
        if (reading.encrypted) {
            p.html = withoutWeb(p.html);
            // An invitation would be answered, and filed in the calendar, in
            // the open. It stays a file.
            if (!p.calendar.isEmpty()) {
                if (std::none_of(p.attachments.cbegin(), p.attachments.cend(), [](const Parsed::Att &a) { return a.mime == QLatin1String("text/calendar"); })) {
                    p.attachments.append({QStringLiteral("invite.ics"), QStringLiteral("text/calendar"), p.calendar.toUtf8()});
                }
                p.calendar.clear();
            }
        }
        if (result->offeredKey.isEmpty()) {
            for (const Parsed::Att &a : std::as_const(p.attachments)) {
                if (a.mime == QLatin1String("application/pgp-keys") || a.data.left(200).contains("-----BEGIN PGP PUBLIC KEY BLOCK-----")) {
                    result->offeredKey = a.data;
                    break;
                }
            }
        }

        if (!p.html.isEmpty()) {
            result->html = stripActive(p.html);
            result->paper = designedOnWhite(result->html);
            result->plain = p.plain.isEmpty() ? QTextDocumentFragment::fromHtml(result->html).toPlainText() : p.plain;
        } else {
            result->plain = p.plain;
            result->html = opened ? MessageView::plainToHtml(p.plain) : QString();
        }
        for (auto it = remoteImageRe().globalMatch(result->html); it.hasNext();) {
            const auto m = it.next();
            ++result->remoteImages;
            if (trackerTag(m.captured(0), m.captured(1))) {
                result->trackerUrls.insert(m.captured(1));
            }
        }
        // Pictures the message carries, decoded now rather than while the
        // window lays the message out.
        for (auto it = p.inlineParts.cbegin(); it != p.inlineParts.cend(); ++it) {
            const QImage image = decodeInline(it.value());
            if (!image.isNull()) {
                result->images.insert(it.key(), image);
            }
        }
        static const QRegularExpression dataSrc(QStringLiteral(R"(\bsrc\s*=\s*["'](data:image/[^"']+)["'])"), QRegularExpression::CaseInsensitiveOption);
        for (auto it = dataSrc.globalMatch(result->html); it.hasNext();) {
            const QString src = it.next().captured(1);
            const int comma = src.indexOf(QLatin1Char(','));
            if (comma > 0 && src.left(comma).endsWith(QLatin1String(";base64"), Qt::CaseInsensitive) && !result->images.contains(src)) {
                const QImage image = decodeInline(QByteArray::fromBase64(src.mid(comma + 1).toLatin1()));
                if (!image.isNull()) {
                    result->images.insert(src, image);
                }
            }
        }
    };
    QPointer<MessageView> self(this);
    auto done = [self, generation, result, accountId, attached = !file.isEmpty()]() {
        if (!self || generation != self->m_generation) {
            return;
        }
        MessageView *view = self.data();
        view->m_slowTimer.stop();
        view->m_opening = false;
        view->setLoading(false);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        // Stepping through the list: one message after another, no motion.
        view->m_quick = (view->m_shownAt > 0 && now - view->m_shownAt < 300) || InputWatch::instance()->autoRepeat;
        view->m_shownAt = now;
        view->m_slow = false;
        view->clearContent();
        view->m_shownKey = view->m_key;
        view->m_error = result->error;
        view->m_ready = result->error.isEmpty();
        view->m_subject = result->subject;
        view->m_outerSubject = result->outerSubject;
        view->m_offeredKey = result->offeredKey;
        view->m_draftState = result->draftState;
        if (const Crypt::Reading &r = result->protection; r.encrypted || r.partial || !r.signature.isEmpty()) {
            if (r.encrypted) {
                view->m_draftState = r.draft;
            }
            view->m_protection = {{QStringLiteral("encrypted"), r.encrypted}, {QStringLiteral("failure"), r.failure},
                                  {QStringLiteral("signature"), r.signature}, {QStringLiteral("signer"), r.signer},
                                  {QStringLiteral("signerAddress"), r.signerAddress}, {QStringLiteral("fingerprint"), Crypt::spaced(r.fingerprint)},
                                  {QStringLiteral("partial"), r.partial}, {QStringLiteral("signedFrom"), r.signedFrom},
                                  {QStringLiteral("signedTo"), r.signedTo},
                                  {QStringLiteral("signedDate"), r.signedDate.isValid() ? Formats::shortDate(r.signedDate.date()) + QLatin1Char(' ') + Formats::time(r.signedDate) : QString()}};
        }
        view->m_fromName = result->fromName;
        view->m_fromAddress = result->fromAddress;
        view->m_replyTo = result->replyTo;
        view->m_to = result->to;
        view->m_cc = result->cc;
        view->m_toAddresses = result->toAddresses;
        view->m_ccAddresses = result->ccAddresses;
        view->m_messageId = result->messageId;
        view->m_references = result->references;
        view->m_bccAddresses = result->bccAddresses;
        view->m_inReplyTo = result->inReplyTo;
        view->m_importance = result->importance;
        view->m_receiptTo = result->receiptTo;
        view->m_receiptAnswered = result->receiptAnswered;
        view->m_accountName.clear();
        if (const Account *account = MailEngine::instance()->accountData(accountId)) {
            // Own mail in Sent or a reply to oneself.
            if (view->m_fromAddress.compare(account->email, Qt::CaseInsensitive) == 0) {
                view->m_receiptAnswered = true;
            }
            view->m_accountName = MailEngine::instance()->accountList().size() > 1 ? account->name : QString();
        }
        view->m_date = result->date;
        const Parsed &p = result->parsed;
        view->m_inline = p.inlineParts;
        view->m_inlineImages = result->images;
        view->m_calendar = p.calendar;
        view->m_html = result->html;
        view->m_plain = result->plain;
        view->m_paper = result->paper;
        view->m_remoteImages = result->remoteImages;
        view->m_trackerUrls = result->trackerUrls;
        view->m_trackers = view->m_trackerUrls.size();
        view->m_unsubscribeMail = result->unsubscribeMail;
        view->m_unsubscribeWeb = result->unsubscribeWeb;
        view->m_oneClick = result->oneClick;
        view->m_sender = result->sender;
        if (view->m_ready && !attached) {
            MailEngine::instance()->countTrackers(view->m_trackers, view->m_messageId.isEmpty() ? view->m_key : view->m_messageId);
        }
        // An attached message can claim to be from anyone, so a sender always
        // shown pictures from doesn't count here.
        view->m_showPictures = !attached && !view->isEncrypted() && (picturesShown().contains(view->m_shownKey) || view->picturesTrusted());

        for (int i = 0; i < p.attachments.size(); ++i) {
            const auto &a = p.attachments[i];
            view->m_attachmentData.append({a.name, a.mime, a.data});
            view->m_attachments.append(QVariantMap{{QStringLiteral("name"), a.name},
                                                   {QStringLiteral("size"), RegionLocale::numeric().formattedDataSize(a.data.size(), 0, QLocale::DataSizeTraditionalFormat)},
                                                   {QStringLiteral("type"), a.mime},
                                                   {QStringLiteral("index"), i}});
        }
        Q_EMIT view->receiptChanged();
        Q_EMIT view->showPicturesChanged();
        Q_EMIT view->lightSheetChanged();
        Q_EMIT view->unsubscribedChanged();
        Q_EMIT view->loaded();
        view->makeThumbnails();
        view->askAboutSender();
    };
    const auto opening = [self, generation]() {
        if (self && generation == self->m_generation) {
            self->m_opening = true;
            if (!self->m_ready) {
                self->showOpening();
                Q_EMIT self->loaded();
            }
        }
    };
    loadPool()->start([work, finish, done, opening, result]() {
        work();
        const bool concerns = result->waiting && Crypt::concerns(result->waiting);
        if (concerns && Crypt::encrypted(result->waiting)) {
            QMetaObject::invokeMethod(QCoreApplication::instance(), opening, Qt::QueuedConnection);
        }
        const auto rest = [finish, done, result, concerns]() {
            if (result->waiting) {
                finish(concerns);
            }
            QMetaObject::invokeMethod(QCoreApplication::instance(), done, Qt::QueuedConnection);
        };
        // A passphrase prompt can be up for minutes; other messages go on
        // opening meanwhile.
        if (concerns) {
            Crypt::pool()->start(rest);
        } else {
            rest();
        }
    });
}

QImage MessageView::inlineImage(const QString &src) const
{
    if (src.startsWith(QLatin1String("cid:"), Qt::CaseInsensitive)) {
        const QString id = src.mid(4);
        auto it = m_inlineImages.constFind(id);
        if (it == m_inlineImages.cend()) {
            it = m_inlineImages.constFind(QUrl::fromPercentEncoding(id.toUtf8()));
        }
        return it == m_inlineImages.cend() ? QImage() : it.value();
    }
    if (src.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive)) {
        const auto it = m_inlineImages.constFind(src);
        return it != m_inlineImages.cend() ? it.value() : dataImage(src);
    }
    return {};
}

QImage MessageView::dataImage(const QString &src)
{
    const int comma = src.indexOf(QLatin1Char(','));
    if (comma > 0 && src.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive)
        && src.left(comma).endsWith(QLatin1String(";base64"), Qt::CaseInsensitive)) {
        return QImage::fromData(QByteArray::fromBase64(src.mid(comma + 1).toLatin1()));
    }
    return {};
}

QString MessageView::ownAddress(const QString &accountId) const
{
    MailEngine *engine = MailEngine::instance();
    const Account *account = engine->accountData(accountId);
    if (!account) {
        return {};
    }
    // The address the message came to, when it is one of the account's own:
    // an answer goes from whoever the sender wrote to.
    QString self = account->email;
    for (const QString &address : engine->fromAddresses(accountId)) {
        const QString bare = address.section(QLatin1Char('<'), 1).section(QLatin1Char('>'), 0, 0);
        const QString plain = bare.isEmpty() ? address : bare;
        if ((m_toAddresses + QLatin1Char(' ') + m_ccAddresses).contains(plain, Qt::CaseInsensitive)) {
            self = plain;
        }
    }
    return self;
}

void MessageView::unsubscribe()
{
    if (!canUnsubscribe() || unsubscribed()) {
        return;
    }
    const QString key = m_shownKey;
    const auto finished = [this, key](bool done, const QString &openUrl) {
        if (done) {
            listsLeft().insert(key);
            Q_EMIT unsubscribedChanged();
        }
        Q_EMIT unsubscribeFinished(done, openUrl);
    };
    if (m_oneClick) {
        if (!m_network) {
            m_network = new MailNetwork(this);
            m_network->setCookieJar(nullptr);
            m_network->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
        }
        // RFC 8058: a POST with this one field, no cookies, no credentials.
        QNetworkRequest request{QUrl(m_unsubscribeWeb)};
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0"));
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setTransferTimeout(20000);
        QNetworkReply *reply = m_network->post(request, QByteArrayLiteral("List-Unsubscribe=One-Click"));
        const QString web = m_unsubscribeWeb;
        connect(reply, &QNetworkReply::finished, this, [this, reply, finished, web, key]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
                finished(true, {});
            } else if (key == m_shownKey && unsubscribeByMail()) {
                finished(true, {});
            } else {
                // The list's own page, where it can be done by hand.
                finished(false, web);
            }
        });
        return;
    }
    if (unsubscribeByMail()) {
        finished(true, {});
    } else {
        finished(false, m_unsubscribeWeb);
    }
}

// The email RFC 2369 lists accept: to the address given, with the subject
// and words the link asks for, sent through the Outbox like any other.
bool MessageView::unsubscribeByMail()
{
    QString accountId, folder, uid;
    if (m_unsubscribeMail.isEmpty() || !MailEngine::splitKey(m_shownKey, &accountId, &folder, &uid)) {
        return false;
    }
    const QString self = ownAddress(accountId);
    const QUrl url(m_unsubscribeMail);
    const QString to = QUrl::fromPercentEncoding(url.path().toUtf8());
    if (self.isEmpty() || !to.contains(QLatin1Char('@'))) {
        return false;
    }
    const QUrlQuery query(url);
    QString subject = query.queryItemValue(QStringLiteral("subject"), QUrl::FullyDecoded);
    if (subject.isEmpty()) {
        subject = QStringLiteral("unsubscribe");
    }
    QString body = query.queryItemValue(QStringLiteral("body"), QUrl::FullyDecoded);
    if (body.isEmpty()) {
        body = QStringLiteral("unsubscribe");
    }
    MailEngine *engine = MailEngine::instance();
    const Account *account = engine->accountData(accountId);
    CamelMimeMessage *message = camel_mime_message_new();
    CamelInternetAddress *from = camel_internet_address_new();
    camel_internet_address_add(from, account ? account->fullName.toUtf8().constData() : nullptr, self.toUtf8().constData());
    camel_mime_message_set_from(message, from);
    g_object_unref(from);
    CamelInternetAddress *recipient = camel_internet_address_new();
    camel_internet_address_add(recipient, nullptr, to.toUtf8().constData());
    camel_mime_message_set_recipients(message, CAMEL_RECIPIENT_TYPE_TO, recipient);
    g_object_unref(recipient);
    camel_mime_message_set_subject(message, subject.toUtf8().constData());
    camel_mime_message_set_date(message, CAMEL_MESSAGE_DATE_CURRENT, 0);
    camel_mime_message_set_message_id(message, (QUuid::createUuid().toString(QUuid::Id128) + QLatin1Char('@') + self.section(QLatin1Char('@'), 1)).toUtf8().constData());
    const QByteArray words = body.toUtf8();
    camel_mime_part_set_content(CAMEL_MIME_PART(message), words.constData(), words.size(), "text/plain; charset=utf-8");
    GByteArray *bytes = g_byte_array_new();
    CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
    camel_data_wrapper_write_to_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr);
    const QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
    g_object_unref(stream);
    g_object_unref(message);
    engine->queueOutbox(accountId, out);
    engine->sendOutbox();
    return true;
}

QString MessageView::writeAttachment(int index, const QString &dir) const
{
    if (index < 0 || index >= m_attachmentData.size()) {
        return {};
    }
    const Attachment &a = m_attachmentData[index];
    QString name = QFileInfo(a.name).fileName();
    name.replace(QLatin1Char('/'), QLatin1Char('_'));
    if (name.isEmpty()) {
        name = tr("Attachment");
    }
    QDir().mkpath(dir);
    QString path = dir + QLatin1Char('/') + name;
    const QFileInfo info(path);
    for (int n = 2; QFile::exists(path); ++n) {
        path = dir + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(" (%1)").arg(n)
            + (info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix());
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return {};
    }
    file.write(a.data);
    return path;
}

// After the message is up, so a run of large photos never holds up its words.
void MessageView::makeThumbnails()
{
    for (int i = 0; i < m_attachmentData.size(); ++i) {
        const Attachment &a = m_attachmentData[i];
        if (!Previews::hasThumbnail(a.mimeType)) {
            continue;
        }
        QPointer<MessageView> self(this);
        QThreadPool::globalInstance()->start([self, i, key = m_shownKey, data = a.data, mime = a.mimeType] {
            const QString picture = Previews::thumbnail(data, mime);
            if (picture.isEmpty()) {
                return;
            }
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, i, key, picture] {
                if (self && self->m_shownKey == key && i < self->m_attachments.size()) {
                    self->m_thumbnails.insert(QString::number(i), picture);
                    Q_EMIT self->thumbnailsChanged();
                }
            }, Qt::QueuedConnection);
        });
    }
}

bool MessageView::isSecret() const
{
    return isEncrypted() || (m_key.startsWith(QLatin1String("file:")) && Previews::isSecret(QUrl(m_key).toLocalFile()));
}

QUrl MessageView::previewFile(int index) const
{
    if (index < 0 || index >= m_attachmentData.size()) {
        return {};
    }
    const QString path = Previews::place(m_attachmentData[index].name, m_attachmentData[index].data, isSecret());
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

void MessageView::openAttachment(int index)
{
    // A decrypted file is only ever put where it goes when Mail closes, or
    // where the person saves it.
    if (isSecret()) {
        if (const QUrl file = previewFile(index); !file.isEmpty()) {
            QDesktopServices::openUrl(file);
        }
        return;
    }
    // Opened from a private folder only this user can read, so another
    // account on the PC can't pick it up.
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/open");
    const QString path = writeAttachment(index, dir);
    if (!path.isEmpty()) {
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void MessageView::saveAttachment(int index)
{
    const QString path = writeAttachment(index, QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    if (!path.isEmpty()) {
        Q_EMIT attachmentSaved(path);
    }
}

void MessageView::saveAllAttachments()
{
    QString last;
    for (int i = 0; i < m_attachmentData.size(); ++i) {
        last = writeAttachment(i, QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    }
    if (!last.isEmpty()) {
        Q_EMIT attachmentSaved(QFileInfo(last).absolutePath());
    }
}

QVariantMap MessageView::replyData(const QString &mode) const
{
    QString accountId, folder, uid;
    MailEngine::splitKey(m_shownKey, &accountId, &folder, &uid);
    const Account *account = MailEngine::instance()->accountData(accountId);
    const QString self = account ? account->email.toLower() : QString();

    QVariantMap data;
    data.insert(QStringLiteral("accountId"), accountId);
    // Replies go from the address the message was sent to, when that is one
    // of the account's extra From addresses.
    QStringList own;
    for (const QString &address : MailEngine::instance()->fromAddresses(accountId)) {
        const QString bare = address.section(QLatin1Char('<'), 1).section(QLatin1Char('>'), 0, 0);
        own << (bare.isEmpty() ? address : bare).toLower();
        if (own.size() > 1 && (m_toAddresses + QLatin1Char(' ') + m_ccAddresses).toLower().contains(own.last())) {
            data.insert(QStringLiteral("from"), address);
        }
    }
    QString subject = m_subject;
    static const QRegularExpression prefix(QStringLiteral(R"(^\s*(re|fw|fwd|aw|sv|antw)\s*:\s*)"), QRegularExpression::CaseInsensitiveOption);
    if (mode == QLatin1String("forward")) {
        if (!subject.contains(QRegularExpression(QStringLiteral(R"(^\s*(fw|fwd)\s*:)"), QRegularExpression::CaseInsensitiveOption))) {
            subject = QStringLiteral("Fw: ") + subject;
        }
    } else if (!prefix.match(subject).hasMatch()) {
        subject = QStringLiteral("Re: ") + subject;
    }
    data.insert(QStringLiteral("subject"), subject);
    // One that didn't open is answered as encrypted all the same, and so
    // is one there is no telling about yet.
    data.insert(QStringLiteral("encrypted"), isEncrypted() || !answerable());
    data.insert(QStringLiteral("decrypted"), isEncrypted() && m_protection.value(QStringLiteral("failure")).toString().isEmpty());

    if (mode != QLatin1String("forward")) {
        const QString sender = m_replyTo.isEmpty() ? (m_fromName.isEmpty() || m_fromName == m_fromAddress ? m_fromAddress : QStringLiteral("%1 <%2>").arg(m_fromName, m_fromAddress)) : m_replyTo;
        QStringList to{sender};
        QStringList cc;
        if (mode == QLatin1String("replyAll")) {
            for (const QString &a : m_toAddresses.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
                const bool mine = std::any_of(own.cbegin(), own.cend(), [&a](const QString &o) {
                    return a.toLower().contains(o);
                });
                if (!a.toLower().contains(self) && !mine && !a.toLower().contains(m_fromAddress.toLower())) {
                    to << a;
                }
            }
            for (const QString &a : m_ccAddresses.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
                const bool mine = std::any_of(own.cbegin(), own.cend(), [&a](const QString &o) {
                    return a.toLower().contains(o);
                });
                if (!a.toLower().contains(self) && !mine) {
                    cc << a;
                }
            }
        }
        data.insert(QStringLiteral("to"), to);
        data.insert(QStringLiteral("cc"), cc);
        data.insert(QStringLiteral("inReplyTo"), m_messageId);
        data.insert(QStringLiteral("references"), (m_references + QLatin1Char(' ') + QLatin1Char('<') + m_messageId + QLatin1Char('>')).trimmed());
    }
    const QString when = date();
    const QString from = m_fromName.isEmpty() || m_fromName == m_fromAddress ? m_fromAddress : QStringLiteral("%1 <%2>").arg(m_fromName, m_fromAddress);
    QStringList lines = tr("From: %1\nSent: %2\nTo: %3\nSubject: %4").split(QLatin1Char('\n'));
    if (!m_cc.isEmpty() && lines.size() == 4) {
        lines.insert(3, HtmlView::tr("Cc: %1").replace(QLatin1String("%1"), QLatin1String("%5")));
    }
    const QStringList values{from, when, m_to, m_subject, m_cc};
    QStringList plainLines, richLines;
    for (const QString &line : std::as_const(lines)) {
        const qsizetype at = line.indexOf(QLatin1Char('%'));
        const int which = at >= 0 && at + 1 < line.size() ? line.at(at + 1).digitValue() : 0;
        if (which < 1 || which > values.size()) {
            continue;
        }
        const QString &value = values.at(which - 1);
        plainLines << line.left(at) + value + line.mid(at + 2);
        richLines << QStringLiteral("<b>%1</b>%2%3").arg(line.left(at).toHtmlEscaped(), value.toHtmlEscaped(), line.mid(at + 2).toHtmlEscaped());
    }
    data.insert(QStringLiteral("quoteHeader"), plainLines.join(QLatin1Char('\n')));
    data.insert(QStringLiteral("quote"), m_plain.trimmed());
    if (m_ready) {
        data.insert(QStringLiteral("original"), Quoted::frame(richLines.join(QStringLiteral("<br>")), quotable()));
        // Ordinary mail goes into the text being written. Designed mail, and
        // mail with pictures kept elsewhere, is shown as it was sent until
        // someone edits it, because the editor knows less HTML.
        data.insert(QStringLiteral("originalEditable"), !m_paper && m_remoteImages == 0);
        data.insert(QStringLiteral("originalPictures"), m_showPictures);
        data.insert(QStringLiteral("originalPaper"), m_paper);
    }
    if (mode == QLatin1String("forward")) {
        data.insert(QStringLiteral("files"), attachedFiles());
    }
    return data;
}

// The message's files, for a composer to carry on.
QVariantList MessageView::attachedFiles() const
{
    QVariantList files;
    for (const Attachment &a : m_attachmentData) {
        files.append(QVariantMap{{QStringLiteral("name"), a.name}, {QStringLiteral("mimeType"), a.mimeType}, {QStringLiteral("data"), a.data}});
    }
    return files;
}

// The message's HTML with the pictures it carries in it as data, for a
// composer, which files them as parts of their own again.
QString MessageView::carriedHtml() const
{
    QString html = m_html;
    static const QRegularExpression cid(QStringLiteral(R"(src\s*=\s*["']cid:([^"']+)["'])"), QRegularExpression::CaseInsensitiveOption);
    for (auto m = cid.match(html); m.hasMatch(); m = cid.match(html, m.capturedStart() + 1)) {
        const QString id = QUrl::fromPercentEncoding(m.captured(1).toUtf8());
        const QByteArray bytes = m_inline.value(id);
        if (bytes.isEmpty()) {
            continue;
        }
        const QString type = QMimeDatabase().mimeTypeForData(bytes).name();
        html.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("src=\"data:%1;base64,%2\"").arg(type, QString::fromLatin1(bytes.toBase64())));
    }
    return html;
}

// The same without its tracking pictures: a reply passes nobody's on.
QString MessageView::quotable() const
{
    QString html = carriedHtml();
    for (auto m = remoteImageRe().match(html); m.hasMatch();) {
        if (m_trackerUrls.contains(m.captured(1))) {
            html.remove(m.capturedStart(), m.capturedLength());
            m = remoteImageRe().match(html, m.capturedStart());
        } else {
            m = remoteImageRe().match(html, m.capturedEnd());
        }
    }
    return html;
}

QVariantMap MessageView::draftData() const
{
    QString accountId, folder, uid;
    MailEngine::splitKey(m_shownKey, &accountId, &folder, &uid);
    QVariantMap data;
    data.insert(QStringLiteral("accountId"), accountId);
    data.insert(QStringLiteral("draft"), true);
    if (editable() && MailEngine::instance()->isDraft(m_shownKey)) {
        data.insert(QStringLiteral("draftUid"), uid);
    }
    const QString from = m_fromName.isEmpty() || m_fromName == m_fromAddress ? m_fromAddress : QStringLiteral("%1 <%2>").arg(m_fromName, m_fromAddress);
    data.insert(QStringLiteral("from"), from);
    data.insert(QStringLiteral("to"), m_toAddresses.split(QStringLiteral(", "), Qt::SkipEmptyParts));
    data.insert(QStringLiteral("cc"), m_ccAddresses.split(QStringLiteral(", "), Qt::SkipEmptyParts));
    data.insert(QStringLiteral("bcc"), m_bccAddresses);
    data.insert(QStringLiteral("replyTo"), m_replyTo);
    data.insert(QStringLiteral("importance"), m_importance);
    data.insert(QStringLiteral("subject"), m_subject);
    data.insert(QStringLiteral("inReplyTo"), m_inReplyTo);
    data.insert(QStringLiteral("references"), m_references);
    data.insert(QStringLiteral("body"), carriedHtml());
    data.insert(QStringLiteral("plain"), m_plain);
    data.insert(QStringLiteral("files"), attachedFiles());
    data.insert(QStringLiteral("encrypted"), isEncrypted());
    data.insert(QStringLiteral("decrypted"), isEncrypted() && m_protection.value(QStringLiteral("failure")).toString().isEmpty());
    data.insert(QStringLiteral("draftState"), m_draftState);
    return data;
}

void MessageView::answerReceipt(bool send)
{
    QString accountId, folderName, uid;
    if (m_receiptTo.isEmpty() || !MailEngine::splitKey(m_shownKey, &accountId, &folderName, &uid)) {
        return;
    }
    m_receiptAnswered = true;
    Q_EMIT receiptChanged();
    MailEngine *engine = MailEngine::instance();
    const Account *account = engine->accountData(accountId);
    if (send && account) {
        const QString self = ownAddress(accountId);
        CamelMimeMessage *message = camel_mime_message_new();
        CamelInternetAddress *from = camel_internet_address_new();
        camel_internet_address_add(from, account->fullName.toUtf8().constData(), self.toUtf8().constData());
        camel_mime_message_set_from(message, from);
        g_object_unref(from);
        CamelInternetAddress *to = camel_internet_address_new();
        camel_address_unformat(CAMEL_ADDRESS(to), m_receiptTo.toUtf8().constData());
        camel_mime_message_set_recipients(message, CAMEL_RECIPIENT_TYPE_TO, to);
        g_object_unref(to);
        camel_mime_message_set_subject(message, tr("Read: %1").arg(m_outerSubject).toUtf8().constData());
        camel_mime_message_set_date(message, CAMEL_MESSAGE_DATE_CURRENT, 0);
        camel_mime_message_set_message_id(message, (QUuid::createUuid().toString(QUuid::Id128) + QLatin1Char('@') + self.section(QLatin1Char('@'), 1)).toUtf8().constData());
        camel_medium_set_header(CAMEL_MEDIUM(message), "Auto-Submitted", "auto-replied");

        // A disposition notification (RFC 8098): words for people, then the
        // part mail programs read to tick the message as read.
        CamelMultipart *report = camel_multipart_new();
        camel_data_wrapper_set_mime_type(CAMEL_DATA_WRAPPER(report), "multipart/report; report-type=disposition-notification");
        camel_multipart_set_boundary(report, nullptr);
        const QString words = tr("Your message\n\nTo: %1\nSubject: %2\nSent: %3\n\nwas read on %4.")
                                  .arg(m_to, m_outerSubject, date(), Formats::shortDate(QDate::currentDate()) + QLatin1Char(' ') + Formats::time(QDateTime::currentDateTime()));
        CamelMimePart *text = camel_mime_part_new();
        const QByteArray wordBytes = words.toUtf8();
        camel_mime_part_set_content(text, wordBytes.constData(), wordBytes.size(), "text/plain; charset=utf-8");
        camel_mime_part_set_encoding(text, CAMEL_TRANSFER_ENCODING_QUOTEDPRINTABLE);
        camel_multipart_add_part(report, text);
        g_object_unref(text);
        const QByteArray fields = "Final-Recipient: rfc822; " + self.toUtf8() + "\r\n"
            + (m_messageId.isEmpty() ? QByteArray() : "Original-Message-ID: <" + m_messageId.toUtf8() + ">\r\n")
            + "Disposition: manual-action/MDN-sent-manually; displayed\r\n";
        CamelMimePart *notification = camel_mime_part_new();
        camel_mime_part_set_content(notification, fields.constData(), fields.size(), "message/disposition-notification");
        camel_multipart_add_part(report, notification);
        g_object_unref(notification);
        camel_medium_set_content(CAMEL_MEDIUM(message), CAMEL_DATA_WRAPPER(report));
        g_object_unref(report);

        GByteArray *bytes = g_byte_array_new();
        CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
        camel_data_wrapper_write_to_stream_sync(CAMEL_DATA_WRAPPER(message), stream, nullptr, nullptr);
        const QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
        g_object_unref(stream);
        g_object_unref(message);
        engine->queueOutbox(accountId, out);
        engine->sendOutbox();
    }
    engine->run([engine, accountId, folderName, uid]() {
        if (CamelFolder *folder = engine->folderSync(accountId, folderName, nullptr)) {
            camel_folder_set_message_user_flag(folder, uid.toUtf8().constData(), "$MDNSent", TRUE);
            camel_folder_synchronize_sync(folder, FALSE, nullptr, nullptr);
        }
    });
}

void MessageView::copyText() const
{
    copyWords(m_plain);
}

void MessageView::copyWords(const QString &text, bool selection) const
{
    auto *data = new QMimeData;
    data->setText(text);
    if (isSecret()) {
        // Klipper keeps nothing marked so.
        data->setData(QStringLiteral("x-kde-passwordManagerHint"), QByteArrayLiteral("secret"));
    }
    QGuiApplication::clipboard()->setMimeData(data, selection ? QClipboard::Selection : QClipboard::Clipboard);
}

void MessageView::copyToClipboard(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

QString MessageView::plainToHtml(const QString &text)
{
    static const QRegularExpression url(QStringLiteral(R"((https?://[^\s<>"]+[^\s<>".,;:!?)\]]))"));
    QString out;
    bool inQuote = false;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        const bool quoted = line.startsWith(QLatin1Char('>'));
        if (quoted && !inQuote) {
            out += QStringLiteral("<blockquote>");
        } else if (!quoted && inQuote) {
            out += QStringLiteral("</blockquote>");
        }
        inQuote = quoted;
        if (quoted) {
            line = line.mid(1);
            if (line.startsWith(QLatin1Char(' '))) {
                line = line.mid(1);
            }
        }
        QString escaped = line.toHtmlEscaped();
        escaped.replace(url, QStringLiteral(R"(<a href="\1">\1</a>)"));
        out += escaped + QStringLiteral("<br>");
    }
    if (inQuote) {
        out += QStringLiteral("</blockquote>");
    }
    return QStringLiteral("<div class=\"plain\">") + out + QStringLiteral("</div>");
}
